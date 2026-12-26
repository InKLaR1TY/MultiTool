#include "store.h"

#include "shared/paths.h"
#include "shared/strings.h"

#include <bcrypt.h>
#include <dpapi.h>
#include <objbase.h>

#include <algorithm>
#include <chrono>
#include <set>

namespace mt::clip {
namespace {

constexpr std::size_t searchable = 4000;
constexpr std::int64_t queueLife = 3600;
constexpr std::int64_t maxBlob = 100ll * 1024 * 1024;

std::string sha256(const Content& content) {
    std::string data = content.kind() + '\0';
    if (!content.files.empty()) for (const auto& file : content.files) data += file + '\0';
    else data += content.text.empty() ? content.image : content.text;
    unsigned char digest[32]{};
    if (BCryptHash(BCRYPT_SHA256_ALG_HANDLE, nullptr, 0, reinterpret_cast<PUCHAR>(data.data()), static_cast<ULONG>(data.size()), digest, sizeof(digest)) < 0) return {};
    std::string text;
    for (const auto byte : digest) {
        constexpr char digits[] = "0123456789abcdef";
        text += digits[byte >> 4];
        text += digits[byte & 15];
    }
    return text;
}

std::string newId() {
    GUID guid{};
    if (FAILED(CoCreateGuid(&guid))) return {};
    wchar_t text[40]{};
    StringFromGUID2(guid, text, 40);
    return wideToUtf8(std::wstring_view(text).substr(1, 36)).value_or("");
}

bool validId(std::string_view id) {
    return id.size() == 36 && std::ranges::all_of(id, [](unsigned char ch) { return std::isxdigit(ch) || ch == '-'; });
}

std::string shortened(std::string_view text, std::size_t limit) {
    if (text.size() <= limit) return std::string(text);
    while (limit && (static_cast<unsigned char>(text[limit]) & 0xC0) == 0x80) --limit;
    return std::string(text.substr(0, limit));
}

void putPart(std::string& out, char tag, std::string_view data) {
    if (data.empty()) return;
    out += tag;
    const auto size = static_cast<std::uint32_t>(data.size());
    out.append(reinterpret_cast<const char*>(&size), sizeof(size));
    out += data;
}

std::string pack(const Content& content) {
    std::string out = "MTC1";
    putPart(out, 't', content.text);
    putPart(out, 'h', content.html);
    putPart(out, 'r', content.rtf);
    putPart(out, 'i', content.image);
    for (const auto& file : content.files) putPart(out, 'f', file);
    return out;
}

std::optional<Content> unpack(std::string_view data) {
    if (!data.starts_with("MTC1")) return std::nullopt;
    data.remove_prefix(4);
    Content content;
    while (!data.empty()) {
        std::uint32_t size = 0;
        if (data.size() < 5) return std::nullopt;
        std::copy_n(data.data() + 1, sizeof(size), reinterpret_cast<char*>(&size));
        if (data.size() - 5 < size) return std::nullopt;
        const auto part = std::string(data.substr(5, size));
        switch (data.front()) {
        case 't': content.text = part; break;
        case 'h': content.html = part; break;
        case 'r': content.rtf = part; break;
        case 'i': content.image = part; break;
        case 'f': content.files.push_back(part); break;
        default: return std::nullopt;
        }
        data.remove_prefix(5 + size);
    }
    return content;
}

std::optional<std::string> readSecret(const std::filesystem::path& file, bool* missing = nullptr) {
    const WinHandle handle(CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr));
    LARGE_INTEGER size{};
    if (!handle) {
        const auto code = GetLastError();
        if (missing) *missing = code == ERROR_FILE_NOT_FOUND || code == ERROR_PATH_NOT_FOUND;
        return std::nullopt;
    }
    if (!GetFileSizeEx(handle.get(), &size) || size.QuadPart > maxBlob + 65536) return std::nullopt;
    std::string data(static_cast<std::size_t>(size.QuadPart), '\0');
    DWORD read = 0;
    if (!ReadFile(handle.get(), data.data(), static_cast<DWORD>(data.size()), &read, nullptr) || read != data.size()) return std::nullopt;
    return unprotect(data);
}

bool writeSecret(const std::filesystem::path& file, std::string_view data) {
    const auto secret = protect(data);
    return secret && writeFileAtomic(file, *secret);
}

}

bool fits(const Content& content, const Limits& limits) {
    const auto size = static_cast<std::int64_t>(pack(content).size());
    return size <= maxBlob && size <= std::int64_t(limits.megabytes) * 1024 * 1024;
}

Limits limitsFrom(const Json& settings) {
    const auto& options = settings["clipboard"];
    const auto pick = [&](std::string_view name, int fallback, int low, int high) {
        return static_cast<int>(std::clamp<std::int64_t>(options[name].asInt(fallback), low, high));
    };
    return {pick("items", 300, 20, 2000), pick("days", 30, 1, 365), pick("megabytes", 200, 10, 2000)};
}

std::filesystem::path storeFolder() { return localDataDir() / L"clipboard"; }

std::int64_t unixNow() {
    return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
}

std::optional<std::string> protect(std::string_view data) {
    DATA_BLOB source{static_cast<DWORD>(data.size()), reinterpret_cast<BYTE*>(const_cast<char*>(data.data()))}, result{};
    if (!CryptProtectData(&source, L"MultiTool", nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &result)) return std::nullopt;
    std::string value(reinterpret_cast<const char*>(result.pbData), result.cbData);
    LocalFree(result.pbData);
    return value;
}

std::optional<std::string> unprotect(std::string_view data) {
    DATA_BLOB source{static_cast<DWORD>(data.size()), reinterpret_cast<BYTE*>(const_cast<char*>(data.data()))}, result{};
    if (!CryptUnprotectData(&source, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &result)) return std::nullopt;
    std::string value(reinterpret_cast<const char*>(result.pbData), result.cbData);
    SecureZeroMemory(result.pbData, result.cbData);
    LocalFree(result.pbData);
    return value;
}

class Store::Lock {
public:
    explicit Lock(const std::filesystem::path& folder) {
        std::error_code error;
        std::filesystem::create_directories(folder, error);
        const auto file = folder / L"lock";
        for (const auto end = GetTickCount64() + 4000; GetTickCount64() < end; Sleep(15)) {
            handle_.reset(CreateFileW(file.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_HIDDEN, nullptr));
            if (handle_ || GetLastError() != ERROR_SHARING_VIOLATION) break;
        }
    }
    explicit operator bool() const { return static_cast<bool>(handle_); }

private:
    WinHandle handle_;
};

Store::Store(std::filesystem::path folder) : folder_(std::move(folder)) { reload(); }

bool Store::reload() {
    const Lock lock(folder_);
    ready_ = lock && read();
    return ready_;
}

bool Store::read() {
    items_.clear();
    queue_.clear();
    bool missing = false;
    const auto data = readSecret(folder_ / L"index.bin", &missing);
    if (!data) return missing;
    const auto root = parseJson(*data);
    if (!root || !root->isObject()) return false;
    const Json& index = *root;
    for (const auto& value : index["items"].asArray()) {
        Item item;
        item.id = value["id"].asString();
        item.kind = value["kind"].asString();
        if (!validId(item.id) || (item.kind != "text" && item.kind != "image" && item.kind != "files")) continue;
        item.preview = value["preview"].asString();
        item.source = value["source"].asString();
        item.hash = value["hash"].asString();
        item.time = value["time"].asInt();
        item.size = value["size"].asInt();
        item.count = static_cast<int>(value["count"].asInt());
        item.pinned = value["pinned"].asBool();
        item.rich = value["rich"].asBool();
        items_.push_back(std::move(item));
    }
    queued_ = index["queued"].asInt();
    for (const auto& value : index["queue"].asArray()) if (validId(value.asString())) queue_.push_back(value.asString());
    return true;
}

bool Store::write() const {
    Json::Array items, queue;
    for (const auto& item : items_) {
        items.push_back(Json::Object{{"id", item.id}, {"kind", item.kind}, {"preview", item.preview}, {"source", item.source}, {"hash", item.hash},
            {"time", item.time}, {"size", item.size}, {"count", item.count}, {"pinned", item.pinned}, {"rich", item.rich}});
    }
    for (const auto& id : queue_) queue.emplace_back(id);
    return writeSecret(folder_ / L"index.bin", dumpJson(Json::Object{{"version", 1}, {"items", std::move(items)}, {"queue", std::move(queue)}, {"queued", queued_}}));
}

bool Store::sweep() const {
    std::set<std::wstring> known{L"index.bin", L"lock"};
    for (const auto& item : items_) {
        const auto name = utf8ToWide(item.id).value_or(L"");
        known.insert(name + L".bin");
        known.insert(name + L".thumb");
    }
    std::error_code error;
    bool clean = true;
    for (std::filesystem::directory_iterator entry(folder_, error), end; !error && entry != end; entry.increment(error))
        if (!known.contains(entry->path().filename().native()) && !DeleteFileW(entry->path().c_str())) clean = false;
    return clean && !error;
}

void Store::apply(const Limits& limits, std::int64_t now) {
    const std::int64_t oldest = now - std::int64_t(limits.days) * 86400, budget = std::int64_t(limits.megabytes) * 1024 * 1024;
    std::int64_t used = 0;
    int count = 0;
    std::vector<Item> kept;
    for (auto& item : items_) {
        const bool fits = item.pinned || (item.time >= oldest && count < limits.items && used + item.size <= budget);
        if (!fits) continue;
        if (!item.pinned) {
            used += item.size;
            ++count;
        }
        kept.push_back(std::move(item));
    }
    items_ = std::move(kept);
    std::erase_if(queue_, [&](const std::string& id) { return std::ranges::find(items_, id, &Item::id) == items_.end(); });
}

bool Store::add(const Content& content, std::string source, const Limits& limits, std::string_view thumbnail, std::int64_t now) {
    const auto kind = content.kind();
    const auto blob = pack(content);
    const auto size = static_cast<std::int64_t>(blob.size() + thumbnail.size());
    if (kind.empty() || size > maxBlob || size > std::int64_t(limits.megabytes) * 1024 * 1024) return false;
    const auto hash = sha256(content);
    if (hash.empty()) return false;
    const Lock lock(folder_);
    if (!lock || !read()) return false;
    Item item;
    if (const auto same = std::ranges::find(items_, hash, &Item::hash); same != items_.end()) {
        const bool poorer = same->rich && content.html.empty() && content.rtf.empty();
        if (source.empty() || poorer) {
            same->time = now;
            std::rotate(items_.begin(), same, same + 1);
            return write();
        }
        item = std::move(*same);
        items_.erase(same);
    } else {
        item.id = newId();
        item.hash = hash;
        item.kind = kind;
        item.count = static_cast<int>(content.files.size());
    }
    if (item.id.empty()) return false;
    item.time = now;
    item.size = size;
    item.source = std::move(source);
    item.rich = !content.html.empty() || !content.rtf.empty();
    if (kind == "text") item.preview = shortened(content.text, searchable);
    else if (kind == "files") {
        std::string names;
        for (const auto& file : content.files) names += (names.empty() ? "" : "\n") + file;
        item.preview = shortened(names, searchable);
    }
    const auto name = utf8ToWide(item.id).value_or(L"");
    if (!writeSecret(folder_ / (name + L".bin"), blob)) return false;
    if (!thumbnail.empty() && !writeSecret(folder_ / (name + L".thumb"), thumbnail)) return false;
    items_.insert(items_.begin(), std::move(item));
    apply(limits, now);
    if (!write()) return false;
    sweep();
    return true;
}

std::optional<Content> Store::content(std::string_view id) const {
    if (!validId(id)) return std::nullopt;
    const auto data = readSecret(folder_ / (utf8ToWide(id).value_or(L"") + L".bin"));
    return data ? unpack(*data) : std::nullopt;
}

std::optional<std::string> Store::thumbnail(std::string_view id) const {
    return validId(id) ? readSecret(folder_ / (utf8ToWide(id).value_or(L"") + L".thumb")) : std::nullopt;
}

bool Store::pin(std::string id, bool value) {
    const Lock lock(folder_);
    if (!lock || !read()) return false;
    const auto item = std::ranges::find(items_, id, &Item::id);
    if (item == items_.end()) return false;
    item->pinned = value;
    return write();
}

bool Store::touch(std::string id, std::int64_t now) {
    const Lock lock(folder_);
    if (!lock || !read()) return false;
    const auto item = std::ranges::find(items_, id, &Item::id);
    if (item == items_.end()) return false;
    item->time = now;
    std::rotate(items_.begin(), item, item + 1);
    return write();
}

bool Store::remove(const std::vector<std::string>& ids) {
    const Lock lock(folder_);
    if (!lock || !read()) return false;
    const auto listed = [&](const std::string& id) { return std::ranges::find(ids, id) != ids.end(); };
    std::erase_if(items_, [&](const Item& item) { return listed(item.id); });
    std::erase_if(queue_, listed);
    return write() && sweep();
}

bool Store::clear(bool withPinned) {
    const Lock lock(folder_);
    if (!lock) return false;
    if (!read()) items_.clear();
    std::erase_if(items_, [&](const Item& item) { return withPinned || !item.pinned; });
    std::erase_if(queue_, [&](const std::string& id) { return std::ranges::find(items_, id, &Item::id) == items_.end(); });
    return write() && sweep();
}

bool Store::prune(const Limits& limits, std::int64_t now) {
    const Lock lock(folder_);
    if (!lock || !read()) return false;
    const auto before = items_.size();
    apply(limits, now);
    if (before != items_.size() && !write()) return false;
    return sweep();
}

bool Store::queue(std::vector<std::string> ids, std::int64_t now) {
    const Lock lock(folder_);
    if (!lock || !read()) return false;
    std::erase_if(ids, [&](const std::string& id) { return std::ranges::find(items_, id, &Item::id) == items_.end(); });
    if (now - queued_ > queueLife) queue_.clear();
    queued_ = now;
    queue_.insert(queue_.end(), ids.begin(), ids.end());
    return write();
}

std::optional<std::string> Store::nextQueued() {
    const Lock lock(folder_);
    return lock && read() && !queue_.empty() ? std::optional(queue_.front()) : std::nullopt;
}

bool Store::dropQueued(std::string id, std::size_t* left) {
    const Lock lock(folder_);
    if (!lock || !read()) return false;
    if (!queue_.empty() && queue_.front() == id) queue_.erase(queue_.begin());
    if (left) *left = queue_.size();
    queued_ = unixNow();
    return write();
}

bool matches(const Item& item, std::string_view filter, std::wstring_view query) {
    if (filter == "pinned" ? !item.pinned : !filter.empty() && filter != "all" && item.kind != filter) return false;
    if (query.empty()) return true;
    const auto text = utf8ToWide(item.preview + '\n' + item.source).value_or(L"");
    return FindNLSStringEx(LOCALE_NAME_USER_DEFAULT, FIND_FROMSTART | LINGUISTIC_IGNORECASE, text.data(), static_cast<int>(text.size()),
        query.data(), static_cast<int>(query.size()), nullptr, nullptr, nullptr, 0) >= 0;
}

}
