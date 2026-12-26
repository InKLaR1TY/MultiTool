#include "store.h"

#include "shared/paths.h"
#include "shared/strings.h"

#include <bcrypt.h>

#include <algorithm>
#include <charconv>

namespace mt::helpers {
namespace {

constexpr DWORD lockWait = 5000;
constexpr int copyLimit = 1000;

std::wstring placeName(std::wstring_view name) {
    return L"Local\\MultiTool." + std::wstring(name) + L"." + dataMark();
}

}

Lock::Lock(std::wstring_view name) {
    WinHandle mutex(CreateMutexW(nullptr, FALSE, placeName(name).c_str()));
    const auto state = mutex ? WaitForSingleObject(mutex.get(), lockWait) : WAIT_FAILED;
    if (state != WAIT_OBJECT_0 && state != WAIT_ABANDONED) throw web::ToolError("tools.error.io", "lock");
    mutex_ = std::move(mutex);
}

Lock::~Lock() { if (mutex_) ReleaseMutex(mutex_.get()); }

Store::Store(std::wstring_view file, std::string_view list) : lock_(file), file_(dataDir() / file), list_(list) {
    std::string error;
    FileReadStatus status{};
    const auto bytes = readFile(file_, &error, &status);
    if (!bytes && status != FileReadStatus::Missing) throw web::ToolError("tools.error.io", error);
    if (bytes) if (auto value = parseJson(*bytes); value && value->isObject() && (*value)[list].isArray()) root = std::move(*value);
    if (bytes && root.isNull()) {
        auto aside = file_;
        aside += L".damaged";
        for (int number = 2; !CopyFileW(file_.c_str(), aside.c_str(), TRUE); ++number) {
            if (const auto code = GetLastError(); code != ERROR_FILE_EXISTS || number > copyLimit) throw web::ToolError("tools.error.io", std::to_string(code));
            aside = file_;
            aside += L".damaged-" + std::to_wstring(number);
        }
        root = Json::Object{{list_, Json::Array{}}, {"damaged", narrow(aside.filename().native())}};
        try { save(); } catch (const web::ToolError&) {
            DeleteFileW(aside.c_str());
            throw;
        }
        fresh = true;
    }
    if (root.isNull()) root = Json::Object{{list_, Json::Array{}}};
}

Json* Store::find(std::string_view id) {
    auto& list = items();
    const auto found = std::ranges::find_if(list, [&](const Json& item) { return item["id"].asString() == id; });
    return id.empty() || found == list.end() ? nullptr : &*found;
}

const std::string& Store::damaged() const { return root["damaged"].asString(); }

void Store::forgive() {
    std::erase_if(root.asObject(), [](const auto& entry) { return entry.first == "damaged"; });
}

void Store::save() const { writeFile(file_, dumpJson(root, 1) + "\n"); }

std::int64_t unixNow() {
    return std::chrono::ceil<std::chrono::seconds>(std::chrono::system_clock::now()).time_since_epoch().count();
}

std::string newId() {
    std::uint8_t bytes[8]{};
    if (BCryptGenRandom(nullptr, bytes, sizeof(bytes), BCRYPT_USE_SYSTEM_PREFERRED_RNG) < 0) throw web::ToolError("tools.error.failed", "BCryptGenRandom");
    std::string id;
    for (const auto byte : bytes) {
        id += "0123456789abcdef"[byte >> 4];
        id += "0123456789abcdef"[byte & 15];
    }
    return id;
}

std::string stamp(std::string_view text) {
    std::uint64_t hash = 0xCBF29CE484222325;
    for (const unsigned char byte : text) hash = (hash ^ byte) * 0x100000001B3;
    char digits[17]{};
    const auto end = std::to_chars(digits, digits + 16, hash, 16).ptr;
    return std::string(digits, end) + "-" + std::to_string(text.size());
}

std::wstring wide(std::string_view text) {
    auto value = utf8ToWide(text);
    if (!value) throw web::ToolError("tools.error.input");
    return std::move(*value);
}

std::string narrow(std::wstring_view text) { return wideToUtf8(text).value_or(""); }

const std::string& textField(const Json& input, std::string_view name, std::size_t limit) {
    const auto& value = input[name];
    if (!value.isString() || value.asString().find('\0') != std::string::npos) throw web::ToolError("tools.error.input");
    if (value.asString().size() > limit) throw web::ToolError("tools.error.too_large");
    return value.asString();
}

std::filesystem::path chosenPath(const Json& input, std::string_view name) {
    std::filesystem::path path = wide(textField(input, name, 131072));
    if (!path.is_absolute()) throw web::ToolError("tools.error.path");
    return path;
}

void writeFile(const std::filesystem::path& file, std::string_view bytes) {
    if (std::string error; !writeFileAtomic(file, bytes, &error)) throw web::ToolError("tools.error.io", error);
}

std::string windowsLines(std::string_view text) {
    std::string result;
    result.reserve(text.size() + text.size() / 16);
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '\n' && (!i || text[i - 1] != '\r')) result += '\r';
        result += text[i];
    }
    return result;
}

}
