#include "crypt.h"

#include "cleaning.h"
#include "shared/strings.h"

#include <bcrypt.h>

#include <algorithm>
#include <array>
#include <cstring>

namespace mt::files {
namespace {

constexpr std::uint32_t rounds = 600000;
constexpr std::size_t tagSize = 16, saltSize = 32, plainHeader = 56, headerSize = plainHeader + 8 + 32;
constexpr std::array<std::uint8_t, 8> magic{'M', 'T', 'E', 'N', 'C', 0x1A, 1, 0};
using Header = std::array<std::uint8_t, headerSize>;
using Key = std::array<std::uint8_t, 32>;

template<class Bytes>
struct Wiped : Bytes {
    using Bytes::Bytes;
    ~Wiped() { SecureZeroMemory(this->data(), this->size()); }
};

void require(NTSTATUS status, const char* name) {
    if (status < 0) throw web::ToolError("tools.error.failed", name);
}

void put(std::uint8_t* target, std::uint64_t value, std::size_t size) {
    for (std::size_t i = 0; i < size; ++i) target[i] = static_cast<std::uint8_t>(value >> (8 * i));
}

std::uint64_t get(const std::uint8_t* source, std::size_t size) {
    std::uint64_t value = 0;
    for (std::size_t i = 0; i < size; ++i) value |= static_cast<std::uint64_t>(source[i]) << (8 * i);
    return value;
}

void mac(std::span<const std::uint8_t> key, std::span<const std::uint8_t> data, std::uint8_t* target) {
    require(BCryptHash(BCRYPT_HMAC_SHA256_ALG_HANDLE, const_cast<PUCHAR>(key.data()), static_cast<ULONG>(key.size()), const_cast<PUCHAR>(data.data()), static_cast<ULONG>(data.size()), target, 32), "BCryptHash");
}

bool equal(const std::uint8_t* left, const std::uint8_t* right, std::size_t size) {
    std::uint8_t difference = 0;
    for (std::size_t i = 0; i < size; ++i) difference |= static_cast<std::uint8_t>(left[i] ^ right[i]);
    return !difference;
}

void checksum(const Header& header, std::uint8_t* target) {
    std::array<std::uint8_t, 32> value{};
    require(BCryptHash(BCRYPT_SHA256_ALG_HANDLE, nullptr, 0, const_cast<PUCHAR>(header.data()), plainHeader, value.data(), 32), "BCryptHash");
    std::copy_n(value.begin(), 8, target);
}

struct Keys {
    Wiped<Key> data{}, header{};

    Keys(const Secret& password, std::span<const std::uint8_t> salt, std::uint64_t count) {
        Wiped<Key> master{};
        require(BCryptDeriveKeyPBKDF2(BCRYPT_HMAC_SHA256_ALG_HANDLE, const_cast<PUCHAR>(password.bytes().data()), static_cast<ULONG>(password.bytes().size()),
            const_cast<PUCHAR>(salt.data()), static_cast<ULONG>(salt.size()), count, master.data(), static_cast<ULONG>(master.size()), 0), "BCryptDeriveKeyPBKDF2");
        constexpr std::string_view first = "MultiTool file data", second = "MultiTool file header";
        mac(master, {reinterpret_cast<const std::uint8_t*>(first.data()), first.size()}, data.data());
        mac(master, {reinterpret_cast<const std::uint8_t*>(second.data()), second.size()}, header.data());
    }
};

class Cipher {
public:
    Cipher(std::span<const std::uint8_t> key, const Header& header) : header_(header) {
        require(BCryptGenerateSymmetricKey(BCRYPT_AES_GCM_ALG_HANDLE, &key_, nullptr, 0, const_cast<PUCHAR>(key.data()), static_cast<ULONG>(key.size()), 0), "BCryptGenerateSymmetricKey");
    }
    ~Cipher() { if (key_) BCryptDestroyKey(key_); }
    Cipher(const Cipher&) = delete;
    Cipher& operator=(const Cipher&) = delete;

    bool run(bool encrypt, std::uint64_t index, bool last, std::span<const std::uint8_t> input, std::uint8_t* output, std::uint8_t* tag) {
        std::array<std::uint8_t, 12> nonce{};
        put(nonce.data(), index, 8);
        nonce[8] = last ? 1 : 0;
        BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO info;
        BCRYPT_INIT_AUTH_MODE_INFO(info);
        info.pbNonce = nonce.data(), info.cbNonce = static_cast<ULONG>(nonce.size());
        info.pbAuthData = header_.data(), info.cbAuthData = static_cast<ULONG>(header_.size());
        info.pbTag = tag, info.cbTag = tagSize;
        ULONG written = 0;
        const auto action = encrypt ? BCryptEncrypt : BCryptDecrypt;
        const auto status = action(key_, const_cast<PUCHAR>(input.data()), static_cast<ULONG>(input.size()), &info, nullptr, 0, output, static_cast<ULONG>(input.size()), &written, 0);
        constexpr auto mismatch = static_cast<NTSTATUS>(0xC000A002L);
        if (!encrypt && status == mismatch) return false;
        require(status, encrypt ? "BCryptEncrypt" : "BCryptDecrypt");
        return true;
    }

private:
    BCRYPT_KEY_HANDLE key_ = nullptr;
    Header header_;
};

void wipe(const Json& value) {
    if (!value.isString()) return;
    auto& text = const_cast<std::string&>(value.asString());
    SecureZeroMemory(text.data(), text.size());
}

[[noreturn]] void damaged(const std::wstring& path) { throw web::ToolError("file.decrypt.error.damaged", narrow(nameOf(path))); }

Json process(const Json& input, web::Call& call, bool encrypt) {
    const std::string tool = encrypt ? "file.encrypt" : "file.decrypt";
    const Secret password(input["password"]);
    const auto paths = pathsFrom(input["paths"]);
    const auto folder = input["folder"].asString().empty() ? std::wstring() : pathFrom(input["folder"]);
    const bool remove = input["recycle"].asBool();
    std::uint64_t total = 0;
    for (const auto& path : paths) if (const auto entry = describe(path)) total += entry->size * (encrypt && remove ? 2 : 1);
    Meter meter(call, total);
    Json::Array made, failed;
    std::vector<Known> originals;
    bool cancelled = false;
    for (const auto& path : paths) {
        if (call.stop.stop_requested()) {
            cancelled = true;
            break;
        }
        try {
            meter.at(path);
            const auto entry = describe(path);
            if (!entry) fail(ERROR_FILE_NOT_FOUND, path);
            if (entry->folder()) throw web::ToolError(tool + ".error.folder");
            auto name = nameOf(path);
            if (encrypt) name += cryptExtension;
            else if (name.size() > cryptExtension.size() && equalsIgnoreCase(std::wstring_view(name).substr(name.size() - cryptExtension.size()), cryptExtension)) name.resize(name.size() - cryptExtension.size());
            else throw web::ToolError("file.decrypt.error.format");
            const auto target = joined(folder.empty() ? folderOf(path) : folder, name);
            const auto source = openForReading(path);
            needSpace(folderOf(target), sizeOf(source.get(), path));
            SafeOutput output(target);
            const Sink write = [&](std::span<const std::uint8_t> bytes) { output.write(bytes); };
            if (encrypt) encryptStream(source.get(), path, password, write, meter, call);
            else decryptStream(source.get(), path, password, write, meter, call);
            output.close();
            if (encrypt && remove) {
                const auto check = openForReading(output.temporary());
                decryptStream(check.get(), path, password, [](std::span<const std::uint8_t>) {}, meter, call);
            }
            output.commit();
            made.emplace_back(narrow(target));
            originals.push_back({path, entry->size, milliseconds(entry->modified)});
        } catch (const web::ToolError& error) {
            if (error.key == "tools.error.cancelled") {
                cancelled = true;
                break;
            }
            failed.push_back(failureOf(path, error));
        }
    }
    std::size_t recycled = 0;
    if (encrypt && remove && !cancelled && !originals.empty()) {
        auto result = recycleKnown(originals, call);
        recycled = result["removed"].asArray().size();
        for (auto& item : result["failed"].asArray()) failed.push_back(std::move(item));
    }
    return Json::Object{{"made", std::move(made)}, {"failed", std::move(failed)}, {"recycled", recycled}, {"cancelled", cancelled}};
}

}

Secret::Secret(const Json& value) {
    auto text = utf8ToWide(value.asString());
    wipe(value);
    if (!text || text->empty()) throw web::ToolError("tools.error.input");
    std::wstring normal(text->size() * 3 + 16, L'\0');
    const auto size = NormalizeString(NormalizationC, text->data(), static_cast<int>(text->size()), normal.data(), static_cast<int>(normal.size()));
    const auto* source = size > 0 ? normal.data() : text->data();
    const auto length = size > 0 ? size : static_cast<int>(text->size());
    bytes_.resize(static_cast<std::size_t>(length) * 3);
    const auto count = WideCharToMultiByte(CP_UTF8, 0, source, length, reinterpret_cast<char*>(bytes_.data()), static_cast<int>(bytes_.size()), nullptr, nullptr);
    SecureZeroMemory(text->data(), text->size() * sizeof(wchar_t));
    SecureZeroMemory(normal.data(), normal.size() * sizeof(wchar_t));
    if (count <= 0) throw web::ToolError("tools.error.input");
    bytes_.resize(static_cast<std::size_t>(count));
}

Secret::~Secret() { SecureZeroMemory(bytes_.data(), bytes_.capacity()); }

void encryptStream(HANDLE input, const std::wstring& path, const Secret& password, const Sink& sink, Meter& meter, const web::Call& call) {
    Header header{};
    std::ranges::copy(magic, header.begin());
    put(header.data() + 8, rounds, 4);
    put(header.data() + 12, cryptChunk, 4);
    if (BCryptGenRandom(nullptr, header.data() + 16, saltSize, BCRYPT_USE_SYSTEM_PREFERRED_RNG) < 0) throw web::ToolError("tools.error.failed", "BCryptGenRandom");
    checksum(header, header.data() + plainHeader);
    const Keys keys(password, std::span(header).subspan(16, saltSize), rounds);
    mac(keys.header, std::span(header).first(plainHeader + 8), header.data() + plainHeader + 8);
    sink(header);
    Cipher cipher(keys.data, header);
    std::vector<std::uint8_t> now(cryptChunk), next(cryptChunk), output(cryptChunk + tagSize);
    auto count = readSome(input, now, path);
    for (std::uint64_t index = 0;; ++index) {
        web::stopIfAsked(call);
        const auto after = count == cryptChunk ? readSome(input, next, path) : 0;
        const bool last = !after;
        cipher.run(true, index, last, std::span(now).first(count), output.data(), output.data() + count);
        sink(std::span(output).first(count + tagSize));
        meter.add(count);
        if (last) break;
        now.swap(next);
        count = after;
    }
    SecureZeroMemory(now.data(), now.size());
    SecureZeroMemory(next.data(), next.size());
}

void decryptStream(HANDLE input, const std::wstring& path, const Secret& password, const Sink& sink, Meter& meter, const web::Call& call) {
    Header header{};
    const auto size = readSome(input, header, path);
    if (size < 5 || !std::equal(magic.begin(), magic.begin() + 5, header.begin())) throw web::ToolError("file.decrypt.error.format", narrow(nameOf(path)));
    if (size < headerSize) damaged(path);
    std::array<std::uint8_t, 8> sum{};
    checksum(header, sum.data());
    if (!equal(sum.data(), header.data() + plainHeader, sum.size())) damaged(path);
    if (!std::ranges::equal(magic, std::span(header).first(magic.size()))) throw web::ToolError("file.decrypt.error.version", narrow(nameOf(path)));
    const auto count = get(header.data() + 8, 4);
    const auto chunk = static_cast<std::size_t>(get(header.data() + 12, 4));
    if (count < 100000 || count > 10000000 || chunk < 4096 || chunk > (1 << 26)) damaged(path);
    const Keys keys(password, std::span(header).subspan(16, saltSize), count);
    std::array<std::uint8_t, 32> proof{};
    mac(keys.header, std::span(header).first(plainHeader + 8), proof.data());
    if (!equal(proof.data(), header.data() + plainHeader + 8, proof.size())) throw web::ToolError("file.decrypt.error.password", narrow(nameOf(path)));
    Cipher cipher(keys.data, header);
    std::vector<std::uint8_t> now(chunk + tagSize), next(chunk + tagSize), output(chunk);
    auto have = readSome(input, now, path);
    for (std::uint64_t index = 0;; ++index) {
        web::stopIfAsked(call);
        if (have < tagSize) damaged(path);
        const auto after = have == now.size() ? readSome(input, next, path) : 0;
        const auto length = have - tagSize;
        if (!cipher.run(false, index, !after, std::span(now).first(length), output.data(), now.data() + length)) damaged(path);
        sink(std::span(output).first(length));
        meter.add(have);
        if (!after) break;
        now.swap(next);
        have = after;
    }
    SecureZeroMemory(output.data(), output.size());
}

void addEncrypt(web::Module& module) {
    module.operations["file.encrypt.run"] = [](const Json& input, web::Call& call) { return process(input, call, true); };
}

void addDecrypt(web::Module& module) {
    module.operations["file.decrypt.run"] = [](const Json& input, web::Call& call) { return process(input, call, false); };
}

}
