#include "formats/deflate.h"
#include "formats/io.h"
#include "strings.h"
#include "web/module.h"

#include <windows.h>
#include <bcrypt.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace mt::dev {
namespace {

constexpr std::size_t maxFiles = 1000;
constexpr std::chrono::milliseconds reportEvery{100};

struct Algorithm {
    std::string_view id;
    BCRYPT_ALG_HANDLE plain, keyed;
};

const std::array<Algorithm, 5> algorithms{{
    {"md5", BCRYPT_MD5_ALG_HANDLE, BCRYPT_HMAC_MD5_ALG_HANDLE},
    {"sha1", BCRYPT_SHA1_ALG_HANDLE, BCRYPT_HMAC_SHA1_ALG_HANDLE},
    {"sha256", BCRYPT_SHA256_ALG_HANDLE, BCRYPT_HMAC_SHA256_ALG_HANDLE},
    {"sha384", BCRYPT_SHA384_ALG_HANDLE, BCRYPT_HMAC_SHA384_ALG_HANDLE},
    {"sha512", BCRYPT_SHA512_ALG_HANDLE, BCRYPT_HMAC_SHA512_ALG_HANDLE}
}};

void check(NTSTATUS status) {
    if (status < 0) throw web::ToolError("tools.error.failed", "BCrypt");
}

std::string hex(std::span<const std::uint8_t> bytes) {
    std::string text;
    for (const auto byte : bytes) {
        text += "0123456789abcdef"[byte >> 4];
        text += "0123456789abcdef"[byte & 15];
    }
    return text;
}

class Digest {
public:
    Digest(const Algorithm& algorithm, const std::optional<std::string>& key) {
        std::string secret = key.value_or("");
        check(BCryptCreateHash(key ? algorithm.keyed : algorithm.plain, &hash_, nullptr, 0, key ? reinterpret_cast<PUCHAR>(secret.data()) : nullptr,
            key ? static_cast<ULONG>(secret.size()) : 0, 0));
        SecureZeroMemory(secret.data(), secret.size());
    }
    ~Digest() { if (hash_) BCryptDestroyHash(hash_); }
    Digest(const Digest&) = delete;
    Digest& operator=(const Digest&) = delete;

    void add(std::span<const std::uint8_t> bytes) { check(BCryptHashData(hash_, const_cast<PUCHAR>(bytes.data()), static_cast<ULONG>(bytes.size()), 0)); }

    std::string finish() {
        DWORD size = 0;
        ULONG copied = 0;
        check(BCryptGetProperty(hash_, BCRYPT_HASH_LENGTH, reinterpret_cast<PUCHAR>(&size), sizeof(size), &copied, 0));
        std::vector<std::uint8_t> value(size);
        check(BCryptFinishHash(hash_, value.data(), size, 0));
        return hex(value);
    }

private:
    BCRYPT_HASH_HANDLE hash_ = nullptr;
};

struct Plan {
    std::vector<const Algorithm*> chosen;
    bool crc = false;
    std::optional<std::string> key;

    explicit Plan(const Json& input) {
        if (input["key"].isString()) key = input["key"].asString();
        for (const auto& item : input["algorithms"].asArray()) {
            const auto found = std::ranges::find(algorithms, item.asString(), &Algorithm::id);
            if (found != algorithms.end()) chosen.push_back(&*found);
            else if (item.asString() == "crc32" && !key) crc = true;
            else throw web::ToolError("tools.error.input", item.asString());
        }
        if (chosen.empty() && !crc) throw web::ToolError("tools.error.input");
    }
};

class Sums {
public:
    explicit Sums(const Plan& plan) : plan_(plan) {
        for (const auto* algorithm : plan.chosen) digests_.push_back(std::make_unique<Digest>(*algorithm, plan.key));
    }

    void add(std::span<const std::uint8_t> bytes) {
        for (auto& digest : digests_) digest->add(bytes);
        if (plan_.crc) crc_.update(bytes);
    }

    Json finish() {
        Json::Object values;
        for (std::size_t i = 0; i < digests_.size(); ++i) values.emplace_back(plan_.chosen[i]->id, digests_[i]->finish());
        if (plan_.crc) {
            const auto value = crc_.value();
            const std::array bytes{static_cast<std::uint8_t>(value >> 24), static_cast<std::uint8_t>(value >> 16), static_cast<std::uint8_t>(value >> 8), static_cast<std::uint8_t>(value)};
            values.emplace_back("crc32", hex(bytes));
        }
        return values;
    }

private:
    const Plan& plan_;
    std::vector<std::unique_ptr<Digest>> digests_;
    formats::Crc32 crc_;
};

Json text(const Json& input, web::Call&) {
    if (!input["text"].isString()) throw web::ToolError("tools.error.input");
    const Plan plan(input);
    Sums sums(plan);
    sums.add(formats::asBytes(input["text"].asString()));
    return Json::Object{{"values", sums.finish()}};
}

struct Progress {
    web::Call& call;
    std::uint64_t total = 0, done = 0;
    std::chrono::steady_clock::time_point last{};

    void report(std::size_t file, bool force = false) {
        const auto now = std::chrono::steady_clock::now();
        if (!call.progress || (!force && now - last < reportEvery)) return;
        last = now;
        call.progress(Json::Object{{"file", file}, {"done", done}, {"total", total}});
    }
};

Json files(const Json& input, web::Call& call) {
    const auto& names = input["files"].asArray();
    if (names.empty() || names.size() > maxFiles) throw web::ToolError(names.empty() ? "tools.error.input" : "tools.error.too_large");
    const Plan plan(input);
    std::vector<std::filesystem::path> paths;
    Progress progress{call};
    for (const auto& name : names) {
        const auto path = utf8ToWide(name.asString());
        paths.emplace_back(path.value_or(L""));
        std::error_code error;
        const auto size = std::filesystem::file_size(paths.back(), error);
        if (!error) progress.total += size;
    }
    std::vector<std::uint8_t> buffer(1 << 20);
    Json::Array items;
    for (std::size_t index = 0; index < paths.size(); ++index) {
        const auto& path = paths[index];
        const auto fail = [&](std::string_view key) { items.emplace_back(Json::Object{{"path", names[index]}, {"error", key}}); };
        std::error_code error;
        if (!path.is_absolute() || !std::filesystem::is_regular_file(path, error)) { fail("tools.error.path"); continue; }
        auto file = formats::InputFile::open(path);
        if (!file) { fail("tools.error.io"); continue; }
        Sums sums(plan);
        std::uint64_t size = 0;
        bool failed = false;
        for (;;) {
            web::stopIfAsked(call);
            progress.report(index, !size);
            const auto count = (*file)->read(buffer);
            if (!count) { failed = true; break; }
            if (!*count) break;
            sums.add({buffer.data(), *count});
            size += *count;
            progress.done += *count;
        }
        if (failed) fail("tools.error.io");
        else items.emplace_back(Json::Object{{"path", names[index]}, {"size", size}, {"values", sums.finish()}});
    }
    return Json::Object{{"items", std::move(items)}};
}

}

void addHash(web::Module& module) {
    module.operations["dev.hash.text"] = text;
    module.operations["dev.hash.files"] = files;
}

}
