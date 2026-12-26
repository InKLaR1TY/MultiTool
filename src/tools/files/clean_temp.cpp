#include "clean_temp.h"
#include "holders.h"

#include "shared/strings.h"

#include <shellapi.h>
#include <shlobj.h>

#include <algorithm>

namespace mt::files {
namespace {

constexpr std::int64_t day = 24LL * 3600 * 10'000'000;

std::wstring local(std::wstring_view tail) {
    PWSTR text = nullptr;
    std::wstring path;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &text))) path = joined(text, tail);
    CoTaskMemFree(text);
    return path;
}

std::vector<TempPlace> realPlaces() {
    std::vector<TempPlace> places;
    wchar_t brief[MAX_PATH + 1]{}, text[32768]{};
    if (GetTempPathW(MAX_PATH + 1, brief) && GetLongPathNameW(brief, text, 32768)) {
        std::wstring path = text;
        while (path.size() > 3 && path.back() == L'\\') path.pop_back();
        if (plausibleTemp(path)) places.push_back({"user", {path}, {}});
    }
    std::wstring windows(MAX_PATH, L'\0');
    windows.resize(GetSystemWindowsDirectoryW(windows.data(), MAX_PATH));
    places.push_back({"windows", {joined(windows, L"Temp")}, {}});
    places.push_back({"thumbnails", {local(L"Microsoft\\Windows\\Explorer")}, {L"thumbcache_", L"iconcache_"}});
    places.push_back({"dumps", {local(L"CrashDumps"), local(L"Microsoft\\Windows\\WER\\ReportArchive"), local(L"Microsoft\\Windows\\WER\\ReportQueue")}, {}});
    return places;
}

std::pair<std::uint64_t, std::uint64_t> realBinSize() {
    SHQUERYRBINFO info{sizeof(info)};
    if (FAILED(SHQueryRecycleBinW(nullptr, &info))) return {};
    return {static_cast<std::uint64_t>(info.i64Size), static_cast<std::uint64_t>(info.i64NumItems)};
}

bool realEmptyBin() { return SUCCEEDED(SHEmptyRecycleBinW(nullptr, nullptr, SHERB_NOCONFIRMATION | SHERB_NOPROGRESSUI | SHERB_NOSOUND)); }

struct Unit {
    std::wstring path;
    std::uint64_t size = 0, files = 0;
    bool folder = false;
};

struct Collector {
    std::int64_t limit;
    bool checkUse;
    const web::Call& call;
    Meter& meter;
    Skipped* skipped;
    std::uint64_t recent = 0, used = 0;

    bool old(const Entry& entry) const { return entry.created < limit && entry.modified < limit; }

    bool inUse(const std::wstring& path) const {
        const auto opened = [&](DWORD access, DWORD share) {
            const WinHandle file(CreateFileW(extended(path).c_str(), access, share, nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
            return file ? ERROR_SUCCESS : GetLastError();
        };
        const auto busy = [](DWORD code) { return code == ERROR_SHARING_VIOLATION || code == ERROR_LOCK_VIOLATION || code == ERROR_USER_MAPPED_FILE; };
        if (busy(opened(GENERIC_READ | DELETE, 0))) return true;
        const auto code = opened(FILE_WRITE_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE);
        if (code != ERROR_ACCESS_DENIED) return busy(code);
        const WinHandle file(CreateFileW(extended(path).c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
        if (!file) return true;
        char mark[2]{};
        DWORD count = 0;
        if (!ReadFile(file.get(), mark, 2, &count, nullptr)) return true;
        if (count < 2 || mark[0] != 'M' || mark[1] != 'Z') return false;
        try {
            return !holdersOf({path}).empty();
        } catch (const web::ToolError&) {
            return true;
        }
    }

    bool collect(const std::wstring& folder, std::vector<Unit>& units, const std::vector<std::wstring>& prefixes, int depth) {
        web::stopIfAsked(call);
        std::vector<Entry> entries;
        if (const auto code = listFolder(folder, entries)) {
            if (code != ERROR_FILE_NOT_FOUND && code != ERROR_PATH_NOT_FOUND && skipped) skipped->add(folder, code == ERROR_ACCESS_DENIED ? "denied" : "unreadable");
            return false;
        }
        meter.at(folder);
        meter.add(entries.size());
        bool all = true;
        for (const auto& entry : entries) {
            const auto path = joined(folder, entry.name);
            if (!prefixes.empty() && (entry.folder() || std::ranges::none_of(prefixes, [&](const auto& prefix) { return equalsIgnoreCase(std::wstring_view(entry.name).substr(0, prefix.size()), prefix); }))) {
                all = false;
                continue;
            }
            if (entry.link() || entry.cloud() || depth > 200) {
                all = false;
                if (skipped) skipped->add(path, entry.link() ? "link" : "cloud");
            } else if (entry.folder()) {
                std::vector<Unit> inner;
                const auto before = used;
                const bool whole = collect(path, inner, {}, depth + 1) && old(entry);
                if (!depth && used != before) {
                    all = false;
                    if (skipped) skipped->add(path, "in_use");
                    continue;
                }
                if (whole) {
                    Unit unit{path, 0, 0, true};
                    for (const auto& part : inner) unit.size += part.size, unit.files += part.files;
                    units.push_back(std::move(unit));
                } else {
                    all = false;
                    units.insert(units.end(), std::make_move_iterator(inner.begin()), std::make_move_iterator(inner.end()));
                }
            } else if (!old(entry)) {
                all = false;
                ++recent;
            } else if (checkUse && inUse(path)) {
                all = false;
                ++used;
                if (skipped) skipped->add(path, "in_use");
            } else units.push_back({path, entry.size, 1, false});
        }
        return all;
    }
};

DWORD eraseItem(const std::wstring& path, bool folder, std::int64_t limit) {
    if (!folder) return DeleteFileW(extended(path).c_str()) ? ERROR_SUCCESS : GetLastError();
    std::vector<Entry> entries;
    if (const auto code = listFolder(path, entries)) return code;
    DWORD first = ERROR_SUCCESS;
    for (const auto& entry : entries) {
        if (entry.link()) first = first ? first : ERROR_ACCESS_DENIED;
        else if (!entry.folder() && (entry.created >= limit || entry.modified >= limit)) first = first ? first : ERROR_SHARING_VIOLATION;
        else if (const auto code = eraseItem(joined(path, entry.name), entry.folder(), limit); code && !first) first = code;
    }
    if (first) return first;
    return RemoveDirectoryW(extended(path).c_str()) ? ERROR_SUCCESS : GetLastError();
}

Json scan(const Json&, web::Call& call) {
    Json::Array items;
    Skipped skipped;
    Meter meter(call, 0);
    for (const auto& place : tempHooks().places()) {
        Collector collector{nowTicks() - day, false, call, meter, &skipped};
        std::vector<Unit> units;
        Json::Array folders;
        for (const auto& folder : place.folders) {
            collector.collect(folder, units, place.prefixes, 0);
            folders.emplace_back(narrow(folder));
        }
        std::uint64_t size = 0, files = 0;
        for (const auto& unit : units) size += unit.size, files += unit.files;
        items.push_back(Json::Object{{"id", place.id}, {"folders", std::move(folders)}, {"size", size}, {"files", files}, {"recent", collector.recent}});
    }
    const auto [size, files] = tempHooks().binSize();
    items.push_back(Json::Object{{"id", "bin"}, {"folders", Json::Array{}}, {"size", size}, {"files", files}, {"recent", 0}});
    return Json::Object{{"items", std::move(items)}, {"skipped", skipped.json()}};
}

Json clean(const Json& input, web::Call& call) {
    const auto wanted = [&](std::string_view id) { return std::ranges::any_of(input["ids"].asArray(), [&](const Json& item) { return item.asString() == id; }); };
    Skipped skipped;
    Json::Array failed;
    std::uint64_t bytes = 0, files = 0, bin = 0;
    if (wanted("bin")) {
        const auto before = tempHooks().binSize().first;
        if (tempHooks().binSize().second && !tempHooks().emptyBin()) failed.push_back(Json::Object{{"path", ""}, {"key", "file.clean_temp.error.bin"}, {"detail", ""}});
        else bin = before;
    }
    std::vector<Unit> units;
    Meter looking(call, 0);
    for (const auto& place : tempHooks().places()) {
        if (!wanted(place.id)) continue;
        Collector collector{nowTicks() - day, true, call, looking, &skipped};
        for (const auto& folder : place.folders) collector.collect(folder, units, place.prefixes, 0);
    }
    if (input["permanent"].asBool()) {
        Meter meter(call, units.size());
        for (const auto& unit : units) {
            if (call.stop.stop_requested()) break;
            meter.at(unit.path);
            meter.add(1);
            if (const auto code = eraseItem(unit.path, unit.folder, nowTicks() - day)) failed.push_back(failureOf(unit.path, code));
        }
    } else {
        std::vector<std::wstring> paths;
        for (const auto& unit : units) paths.push_back(unit.path);
        for (auto& item : recycle(paths, call)) if (item["key"].asString() != "tools.error.cancelled") failed.push_back(std::move(item));
    }
    for (const auto& unit : units) if (!exists(unit.path)) bytes += unit.size, files += unit.files;
    return Json::Object{{"size", bytes}, {"files", files}, {"bin", bin}, {"failed", std::move(failed)}, {"skipped", skipped.json()}, {"cancelled", call.stop.stop_requested()}};
}

}

TempHooks& tempHooks() {
    static TempHooks hooks{realPlaces, realBinSize, realEmptyBin};
    return hooks;
}

bool plausibleTemp(const std::wstring& path) {
    if (path.size() <= 3 || path[1] != L':' || networkPlace(path)) return false;
    const auto entry = describe(path);
    if (!entry || !entry->folder() || entry->link()) return false;
    const auto name = folded(nameOf(path));
    return name == L"TEMP" || name == L"TMP";
}

void addCleanTemp(web::Module& module) {
    module.operations["file.clean_temp.scan"] = scan;
    module.operations["file.clean_temp.clean"] = clean;
}

}
