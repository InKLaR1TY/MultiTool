#include "common.h"

#include "shared/paths.h"
#include "shared/strings.h"
#include "shared/temp_marker.h"

#include <bcrypt.h>
#include <shlobj.h>

#include <algorithm>
#include <array>
#include <memory>
#include <set>

namespace mt::files {
namespace {

constexpr std::int64_t epoch = 116444736000000000;
constexpr DWORD shareAll = FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE;

std::int64_t ticks(FILETIME time) { return (static_cast<std::int64_t>(time.dwHighDateTime) << 32) | time.dwLowDateTime; }

std::wstring withoutPrefix(std::wstring_view path) {
    if (path.starts_with(L"\\\\?\\UNC\\")) return L"\\\\" + std::wstring(path.substr(8));
    if (path.starts_with(L"\\\\?\\")) path.remove_prefix(4);
    return std::wstring(path);
}

std::wstring rootOf(const std::wstring& path) { return path.size() > 1 && path[1] == L':' ? path.substr(0, 2) + L"\\" : std::wstring(); }

std::wstring known(REFKNOWNFOLDERID id) {
    PWSTR text = nullptr;
    std::wstring result;
    if (SUCCEEDED(SHGetKnownFolderPath(id, KF_FLAG_DONT_VERIFY, nullptr, &text))) result = text;
    CoTaskMemFree(text);
    return result;
}

const std::vector<std::wstring>& places(Care care) {
    static const auto windows = [] {
        std::wstring text(MAX_PATH, L'\0');
        text.resize(GetSystemWindowsDirectoryW(text.data(), MAX_PATH));
        return std::vector{text};
    }();
    static const auto wider = [] {
        auto list = windows;
        for (const auto& id : {FOLDERID_ProgramFiles, FOLDERID_ProgramFilesX86, FOLDERID_ProgramFilesX64, FOLDERID_ProgramData})
            if (auto place = known(id); !place.empty()) list.push_back(std::move(place));
        return list;
    }();
    return care == Care::Read ? windows : wider;
}

WinHandle look(const std::wstring& path, DWORD flags = 0) {
    return WinHandle(CreateFileW(extended(path).c_str(), 0, shareAll, nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_NO_RECALL | flags, nullptr));
}

bool ownHost(std::wstring_view host) {
    if (equalsIgnoreCase(host, L"localhost") || host.starts_with(L"127.") || equalsIgnoreCase(host, L"--1.ipv6-literal.net") || equalsIgnoreCase(host, L"0--1.ipv6-literal.net")) return true;
    for (const auto kind : {ComputerNameNetBIOS, ComputerNameDnsHostname, ComputerNameDnsFullyQualified, ComputerNamePhysicalDnsHostname}) {
        wchar_t name[256]{};
        DWORD size = 256;
        if (GetComputerNameExW(kind, name, &size) && size && equalsIgnoreCase(host, name)) return true;
    }
    return false;
}

std::wstring withoutShare(const std::wstring& path) {
    if (!path.starts_with(L"\\\\")) return path;
    const auto host = path.find(L'\\', 2);
    if (host == path.npos || !ownHost(std::wstring_view(path).substr(2, host - 2))) return path;
    const auto end = std::min(path.find(L'\\', host + 1), path.size());
    const auto share = std::wstring_view(path).substr(host + 1, end - host - 1);
    if (equalsIgnoreCase(share, L"ADMIN$")) return places(Care::Read).front() + path.substr(end);
    if (share.size() != 2 || share[1] != L'$') return path;
    return std::wstring(1, share[0]) + L":" + (end == path.size() ? L"\\" : path.substr(end));
}

bool systemFile(std::wstring path, Care care) {
    std::set<std::string> guarded;
    for (const auto& place : places(care)) if (const auto file = look(place)) if (auto id = identity(file.get(), true)) guarded.insert(std::move(*id));
    for (; path.size() > 2 && path.find(L'\\', 2) != path.npos; path = folderOf(path))
        if (const auto file = look(path)) if (const auto id = identity(file.get(), true); id && guarded.contains(*id)) return true;
    return false;
}

const std::vector<std::wstring>& programData() {
    static const auto list = [] {
        std::vector<std::wstring> found;
        for (const auto& id : {FOLDERID_LocalAppData, FOLDERID_RoamingAppData, FOLDERID_LocalAppDataLow})
            if (auto place = known(id); !place.empty()) found.push_back(std::move(place));
        return found;
    }();
    return list;
}

}

std::wstring wide(const std::string& text) {
    auto value = utf8ToWide(text);
    if (!value || value->find(L'\0') != value->npos) throw web::ToolError("tools.error.input");
    return std::move(*value);
}

std::string narrow(std::wstring_view text) {
    if (auto exact = wideToUtf8(text)) return std::move(*exact);
    std::string result;
    const auto size = WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr);
    result.resize(static_cast<std::size_t>(std::max(0, size)));
    WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), result.data(), size, nullptr, nullptr);
    return result;
}

std::wstring pathFrom(const Json& value) {
    auto path = withoutPrefix(wide(value.asString()));
    std::ranges::replace(path, L'/', L'\\');
    const bool unc = path.starts_with(L"\\\\") && path.size() > 2 && path[2] != L'.' && path[2] != L'?';
    const bool drive = path.size() >= 3 && ((path[0] >= L'a' && path[0] <= L'z') || (path[0] >= L'A' && path[0] <= L'Z')) && path[1] == L':' && path[2] == L'\\';
    if (!unc && !drive) throw web::ToolError("tools.error.path", value.asString());
    if ((path + L"\\").find(L"\\.\\") != path.npos || (path + L"\\").find(L"\\..\\") != path.npos || path.find(L"\\\\", 1) != path.npos) {
        std::wstring full(32768, L'\0');
        const auto size = GetFullPathNameW(path.c_str(), static_cast<DWORD>(full.size()), full.data(), nullptr);
        if (!size || size >= full.size()) throw web::ToolError("tools.error.path", value.asString());
        full.resize(size);
        path = std::move(full);
    }
    while (path.size() > 3 && path.back() == L'\\') path.pop_back();
    return path;
}

std::vector<std::wstring> pathsFrom(const Json& list) {
    std::vector<std::wstring> result;
    std::set<std::wstring> seen;
    for (const auto& item : list.asArray()) if (auto path = pathFrom(item); seen.insert(folded(path)).second) result.push_back(std::move(path));
    if (result.empty()) throw web::ToolError("tools.error.input");
    if (result.size() > maxItems) throw web::ToolError("files.error.many");
    return result;
}

std::wstring extended(std::wstring_view path) {
    if (path.starts_with(L"\\\\?\\")) return std::wstring(path);
    if (path.starts_with(L"\\\\")) return L"\\\\?\\UNC\\" + std::wstring(path.substr(2));
    return L"\\\\?\\" + std::wstring(path);
}

std::wstring folderOf(std::wstring_view path) {
    const auto slash = path.rfind(L'\\');
    if (slash == path.npos) return {};
    return std::wstring(path.substr(0, slash == 2 && path[1] == L':' ? 3 : slash));
}

std::wstring nameOf(std::wstring_view path) {
    const auto slash = path.rfind(L'\\');
    return std::wstring(slash == path.npos ? path : path.substr(slash + 1));
}

std::wstring joined(std::wstring_view folder, std::wstring_view name) {
    std::wstring result(folder);
    if (!result.empty() && result.back() != L'\\') result += L'\\';
    return result += name;
}

std::wstring folded(std::wstring_view text) {
    if (text.empty()) return {};
    std::wstring result(text.size(), L'\0');
    LCMapStringEx(LOCALE_NAME_INVARIANT, LCMAP_UPPERCASE, text.data(), static_cast<int>(text.size()), result.data(), static_cast<int>(result.size()), nullptr, nullptr, 0);
    return result;
}

bool inside(std::wstring_view path, std::wstring_view folder) {
    while (!folder.empty() && folder.back() == L'\\') folder.remove_suffix(1);
    return !folder.empty() && path.size() >= folder.size() && equalsIgnoreCase(path.substr(0, folder.size()), folder) &&
        (path.size() == folder.size() || path[folder.size()] == L'\\');
}

std::string errorKey(DWORD code) {
    switch (code) {
    case ERROR_FILE_NOT_FOUND: case ERROR_PATH_NOT_FOUND: case ERROR_INVALID_DRIVE: case ERROR_BAD_NETPATH: case ERROR_BAD_NET_NAME: case ERROR_NOT_READY:
        return "tools.error.path";
    case ERROR_ACCESS_DENIED: case ERROR_WRITE_PROTECT: case ERROR_PRIVILEGE_NOT_HELD: return "files.error.denied";
    case ERROR_SHARING_VIOLATION: case ERROR_LOCK_VIOLATION: case ERROR_USER_MAPPED_FILE: case ERROR_BUSY: return "files.error.in_use";
    case ERROR_ALREADY_EXISTS: case ERROR_FILE_EXISTS: return "files.error.exists";
    case ERROR_DISK_FULL: case ERROR_HANDLE_DISK_FULL: return "files.error.space";
    case ERROR_FILE_TOO_LARGE: return "files.error.file_system";
    case ERROR_INVALID_NAME: case ERROR_FILENAME_EXCED_RANGE: case ERROR_BAD_PATHNAME: return "files.error.name";
    case ERROR_CANCELLED: case ERROR_REQUEST_ABORTED: case ERROR_OPERATION_ABORTED: return "tools.error.cancelled";
    default: return "tools.error.io";
    }
}

void fail(DWORD code, std::wstring_view path) {
    const auto key = errorKey(code);
    auto detail = narrow(nameOf(path));
    if (key == "tools.error.io") detail += (detail.empty() ? "" : ", ") + std::to_string(code);
    throw web::ToolError(key, detail);
}

Json failureOf(std::wstring_view path, DWORD code) {
    const auto key = errorKey(code);
    return Json::Object{{"path", narrow(path)}, {"key", key}, {"detail", key == "tools.error.io" ? std::to_string(code) : std::string()}};
}

Json failureOf(std::wstring_view path, const web::ToolError& error) {
    return Json::Object{{"path", narrow(path)}, {"key", error.key}, {"detail", error.detail == narrow(nameOf(path)) ? std::string() : error.detail}};
}

std::int64_t milliseconds(std::int64_t value) { return (value - epoch) / 10000; }
std::int64_t ticksFrom(std::int64_t value) { return value * 10000 + epoch; }

std::int64_t nowTicks() {
    FILETIME now{};
    GetSystemTimeAsFileTime(&now);
    return ticks(now);
}

bool Entry::link() const {
    if (!(attributes & FILE_ATTRIBUTE_REPARSE_POINT)) return false;
    return (tag & 0xFFFF0FFF) != IO_REPARSE_TAG_CLOUD && tag != IO_REPARSE_TAG_DEDUP && tag != IO_REPARSE_TAG_WOF;
}

bool Entry::cloud() const { return attributes & (FILE_ATTRIBUTE_RECALL_ON_DATA_ACCESS | FILE_ATTRIBUTE_RECALL_ON_OPEN | FILE_ATTRIBUTE_OFFLINE); }

std::optional<Entry> describe(const std::wstring& path) {
    WIN32_FIND_DATAW data{};
    const auto search = path.find_first_of(L"*?") == path.npos
        ? FindFirstFileExW(extended(path).c_str(), FindExInfoBasic, &data, FindExSearchNameMatch, nullptr, 0) : INVALID_HANDLE_VALUE;
    if (search == INVALID_HANDLE_VALUE) {
        WIN32_FILE_ATTRIBUTE_DATA info{};
        const bool root = path.size() == 3 || path.starts_with(L"\\\\");
        if (!root || !GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &info)) return std::nullopt;
        return Entry{path, info.dwFileAttributes, 0, 0, 0, ticks(info.ftCreationTime), ticks(info.ftLastWriteTime), ticks(info.ftLastAccessTime)};
    }
    FindClose(search);
    Entry entry{data.cFileName, data.dwFileAttributes, 0, (static_cast<std::uint64_t>(data.nFileSizeHigh) << 32) | data.nFileSizeLow, 0,
        ticks(data.ftCreationTime), ticks(data.ftLastWriteTime), ticks(data.ftLastAccessTime)};
    if (entry.attributes & FILE_ATTRIBUTE_REPARSE_POINT) entry.tag = data.dwReserved0;
    const auto file = look(path, FILE_FLAG_OPEN_REPARSE_POINT);
    FILE_BASIC_INFO basic{};
    FILE_STANDARD_INFO standard{};
    if (file && GetFileInformationByHandleEx(file.get(), FileBasicInfo, &basic, sizeof(basic)) && GetFileInformationByHandleEx(file.get(), FileStandardInfo, &standard, sizeof(standard))) {
        if (!entry.folder() && !entry.link()) entry.size = static_cast<std::uint64_t>(standard.EndOfFile.QuadPart);
        entry.created = basic.CreationTime.QuadPart, entry.modified = basic.LastWriteTime.QuadPart, entry.accessed = basic.LastAccessTime.QuadPart;
    }
    return entry;
}

bool exists(const std::wstring& path) {
    if (GetFileAttributesW(extended(path).c_str()) != INVALID_FILE_ATTRIBUTES) return true;
    const auto code = GetLastError();
    return code != ERROR_FILE_NOT_FOUND && code != ERROR_PATH_NOT_FOUND;
}

DWORD presence(const std::wstring& path) {
    if (GetFileAttributesW(extended(path).c_str()) != INVALID_FILE_ATTRIBUTES) return ERROR_SUCCESS;
    const auto code = GetLastError();
    return code == ERROR_SHARING_VIOLATION ? ERROR_SUCCESS : code == ERROR_PATH_NOT_FOUND ? ERROR_FILE_NOT_FOUND : code;
}

std::optional<std::string> identity(HANDLE file, bool brief) {
    FILE_ID_INFO info{};
    if (!brief && GetFileInformationByHandleEx(file, FileIdInfo, &info, sizeof(info))) {
        const std::span<const std::uint8_t> id(info.FileId.Identifier);
        const bool empty = std::ranges::all_of(id, [](auto byte) { return byte == 0; }) || std::ranges::all_of(id, [](auto byte) { return byte == 255; });
        if (!empty) return std::to_string(info.VolumeSerialNumber) + ":" + hex(id);
    }
    BY_HANDLE_FILE_INFORMATION old{};
    if (!GetFileInformationByHandle(file, &old) || (!old.nFileIndexHigh && !old.nFileIndexLow) || (old.nFileIndexHigh == MAXDWORD && old.nFileIndexLow == MAXDWORD)) return std::nullopt;
    return std::to_string(old.dwVolumeSerialNumber) + "/" + std::to_string(old.nFileIndexHigh) + "/" + std::to_string(old.nFileIndexLow);
}

std::optional<std::string> identity(const std::wstring& path) {
    const auto file = look(path, FILE_FLAG_OPEN_REPARSE_POINT);
    return file ? identity(file.get()) : std::nullopt;
}

std::wstring realPath(const std::wstring& path) {
    std::wstring tail;
    for (auto place = path; !place.empty();) {
        if (const auto file = look(place)) {
            std::wstring full(32768, L'\0');
            const auto size = GetFinalPathNameByHandleW(file.get(), full.data(), static_cast<DWORD>(full.size()), FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
            if (size && size < full.size()) {
                full.resize(size);
                full = withoutPrefix(full);
                return withoutShare(tail.empty() ? full : joined(full, tail));
            }
        }
        const auto folder = folderOf(place);
        if (place.size() <= 3 || folder.size() <= 2 || folder == place) break;
        tail = tail.empty() ? nameOf(place) : joined(nameOf(place), tail);
        place = folder;
    }
    return withoutShare(path);
}

DWORD listFolder(const std::wstring& path, std::vector<Entry>& entries) {
    entries.clear();
    const WinHandle folder(CreateFileW(extended(joined(path, L"")).c_str(), FILE_LIST_DIRECTORY, shareAll, nullptr, OPEN_EXISTING,
        FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_NO_RECALL, nullptr));
    if (!folder) return GetLastError();
    alignas(8) thread_local std::array<std::byte, 65536> buffer;
    for (auto kind = FileFullDirectoryRestartInfo;; kind = FileFullDirectoryInfo) {
        if (!GetFileInformationByHandleEx(folder.get(), kind, buffer.data(), static_cast<DWORD>(buffer.size()))) {
            const auto code = GetLastError();
            return code == ERROR_NO_MORE_FILES || (code == ERROR_FILE_NOT_FOUND && entries.empty()) ? ERROR_SUCCESS : code;
        }
        for (std::size_t offset = 0;;) {
            const auto& info = *reinterpret_cast<const FILE_FULL_DIR_INFO*>(buffer.data() + offset);
            std::wstring name(info.FileName, info.FileNameLength / sizeof(wchar_t));
            if (name != L"." && name != L"..") {
                Entry entry{std::move(name), info.FileAttributes, 0, static_cast<std::uint64_t>(info.EndOfFile.QuadPart), static_cast<std::uint64_t>(info.AllocationSize.QuadPart),
                    info.CreationTime.QuadPart, info.LastWriteTime.QuadPart, info.LastAccessTime.QuadPart};
                if (entry.attributes & FILE_ATTRIBUTE_REPARSE_POINT) entry.tag = info.EaSize;
                entries.push_back(std::move(entry));
            }
            if (!info.NextEntryOffset) break;
            offset += info.NextEntryOffset;
        }
    }
}

bool networkPlace(const std::wstring& path) { return path.starts_with(L"\\\\") || GetDriveTypeW(rootOf(path).c_str()) == DRIVE_REMOTE; }

bool systemText(const std::wstring& path, Care care) {
    if (path.size() > 3 && path[1] == L':') {
        const auto end = path.find(L'\\', 3);
        const auto top = std::wstring_view(path).substr(3, end == path.npos ? path.npos : end - 3);
        for (const auto name : {L"$Recycle.Bin", L"System Volume Information", L"Recovery", L"$WinREAgent", L"$Windows.~BT", L"$Windows.~WS", L"Config.Msi", L"Boot", L"EFI", L"Windows.old", L"Documents and Settings"})
            if (equalsIgnoreCase(top, name)) return true;
    }
    return std::ranges::any_of(places(care), [&](const auto& place) { return inside(path, place); });
}

bool systemPlace(const std::wstring& path, Care care) {
    if (systemText(path, care)) return true;
    const auto real = realPath(path);
    return systemText(real, care) || (real.starts_with(L"\\\\") && systemFile(real, care));
}

bool foreignData(const std::wstring& path, const std::wstring& root) {
    return std::ranges::any_of(programData(), [&](const auto& data) { return inside(path, data) && !inside(root, data); });
}

std::vector<std::wstring>& knownFolders() {
    static auto list = [] {
        std::vector<std::wstring> found;
        for (const auto& id : {FOLDERID_Desktop, FOLDERID_Documents, FOLDERID_Downloads, FOLDERID_Music, FOLDERID_Pictures, FOLDERID_Videos, FOLDERID_Favorites, FOLDERID_Links, FOLDERID_SavedGames,
            FOLDERID_Contacts, FOLDERID_SavedSearches, FOLDERID_Objects3D, FOLDERID_SkyDrive, FOLDERID_SkyDriveDocuments, FOLDERID_SkyDrivePictures, FOLDERID_SkyDriveMusic, FOLDERID_SkyDriveCameraRoll,
            FOLDERID_CameraRoll, FOLDERID_Screenshots, FOLDERID_SavedPictures, FOLDERID_Playlists, FOLDERID_AppCaptures, FOLDERID_RecordedTVLibrary, FOLDERID_Profile, FOLDERID_UserProfiles, FOLDERID_Public,
            FOLDERID_PublicDesktop, FOLDERID_PublicDocuments, FOLDERID_PublicDownloads, FOLDERID_PublicMusic, FOLDERID_PublicPictures, FOLDERID_PublicVideos, FOLDERID_PublicLibraries, FOLDERID_Libraries,
            FOLDERID_Templates, FOLDERID_Recent, FOLDERID_SendTo, FOLDERID_StartMenu, FOLDERID_Programs, FOLDERID_Startup, FOLDERID_AdminTools, FOLDERID_NetHood, FOLDERID_PrintHood})
            for (const auto flags : {KF_FLAG_DONT_VERIFY, KF_FLAG_DONT_VERIFY | KF_FLAG_DEFAULT_PATH}) {
                PWSTR text = nullptr;
                if (SUCCEEDED(SHGetKnownFolderPath(id, static_cast<DWORD>(flags), nullptr, &text)) && text && *text) found.emplace_back(text);
                CoTaskMemFree(text);
            }
        for (const auto name : {L"OneDrive", L"OneDriveConsumer", L"OneDriveCommercial"}) {
            wchar_t text[32768]{};
            if (GetEnvironmentVariableW(name, text, 32768)) found.emplace_back(text);
        }
        const auto count = found.size();
        for (std::size_t i = 0; i < count; ++i) found.push_back(realPath(found[i]));
        return found;
    }();
    return list;
}

void refuseSystemPlace(const std::wstring& path) {
    if (path.size() <= 3 || realPath(path).size() <= 3 || systemPlace(path, Care::Change)) throw web::ToolError("files.error.system", narrow(path));
}

void Skipped::add(std::wstring_view path, std::string_view reason) {
    ++total_;
    if (items_.size() < 500) items_.push_back(Json::Object{{"path", narrow(path)}, {"reason", reason}});
}

Json Skipped::json() const { return Json::Object{{"total", total_}, {"items", items_}}; }

std::vector<std::wstring> walkRoots(const std::vector<std::wstring>& folders, Care care, Skipped& skipped) {
    std::vector<std::wstring> roots;
    auto ordered = folders;
    std::ranges::sort(ordered, {}, &std::wstring::size);
    for (const auto& folder : ordered) {
        const auto entry = describe(folder);
        if (!entry) throw web::ToolError("tools.error.path", narrow(folder));
        if (!entry->folder()) throw web::ToolError("files.error.not_folder", narrow(folder));
        if (std::ranges::any_of(roots, [&](const auto& root) { return inside(folder, root); })) continue;
        if (networkPlace(folder) || networkPlace(realPath(folder))) skipped.add(folder, "network");
        else if (entry->link()) skipped.add(folder, "link");
        else if (systemPlace(folder, care)) skipped.add(folder, "system");
        else roots.push_back(folder);
    }
    return roots;
}

void walk(const std::vector<std::wstring>& roots, const Walk& options, Skipped& skipped, const web::Call& call) {
    struct Place { std::wstring path; int depth; };
    std::vector<Entry> entries;
    for (const auto& root : roots) {
        const auto real = realPath(root);
        std::vector<Place> stack{{root, 0}};
        while (!stack.empty()) {
            web::stopIfAsked(call);
            const auto place = std::move(stack.back());
            stack.pop_back();
            if (const auto code = listFolder(place.path, entries)) {
                skipped.add(place.path, code == ERROR_ACCESS_DENIED ? "denied" : "unreadable");
                continue;
            }
            if (options.entering) options.entering(place.path);
            options.visit(place.path, entries);
            for (auto entry = entries.rbegin(); entry != entries.rend(); ++entry) {
                if (!entry->folder()) continue;
                auto path = joined(place.path, entry->name);
                const auto actual = joined(real, path.substr(joined(root, L"").size()));
                if (entry->link()) skipped.add(path, "link");
                else if (entry->attributes & (FILE_ATTRIBUTE_RECALL_ON_OPEN | FILE_ATTRIBUTE_OFFLINE)) skipped.add(path, "cloud");
                else if (systemText(path, options.care) || systemText(actual, options.care)) skipped.add(path, "system");
                else if (options.care == Care::Change && (foreignData(path, root) || foreignData(actual, real))) skipped.add(path, "programs");
                else if (place.depth < options.depth) stack.push_back({std::move(path), place.depth + 1});
            }
        }
    }
}

std::vector<Item> collect(const Json& input, Skipped& skipped, const web::Call& call) {
    std::vector<Item> items;
    const auto& contents = input["contents"].asString();
    const auto add = [&](std::wstring path, const Entry& entry) {
        if (items.size() >= maxItems) throw web::ToolError("files.error.many");
        items.push_back({std::move(path), entry});
    };
    for (const auto& path : pathsFrom(input["paths"])) {
        web::stopIfAsked(call);
        const auto entry = describe(path);
        if (!entry) {
            skipped.add(path, "missing");
            continue;
        }
        if (entry->folder() && (contents == "files" || contents == "all")) {
            if (systemPlace(path, Care::Change)) {
                skipped.add(path, "system");
                continue;
            }
            Walk options{.care = Care::Change, .depth = contents == "all" ? 1000 : 0};
            options.visit = [&](const std::wstring& folder, const std::vector<Entry>& found) {
                for (const auto& file : found) if (!file.folder() && !(file.attributes & FILE_ATTRIBUTE_SYSTEM)) add(joined(folder, file.name), file);
            };
            walk({path}, options, skipped, call);
        } else if (path.size() <= 3) {
            skipped.add(path, "system");
        } else {
            add(joined(folderOf(path), entry->name), *entry);
        }
    }
    return items;
}

Json itemJson(const Item& item) {
    const auto& entry = item.entry;
    return Json::Object{{"path", narrow(item.path)}, {"directory", entry.folder()}, {"size", entry.size}, {"cloud", entry.cloud()}, {"hidden", entry.hidden()},
        {"created", milliseconds(entry.created)}, {"modified", milliseconds(entry.modified)}, {"accessed", milliseconds(entry.accessed)}};
}

Json listItems(const Json& input, web::Call& call) {
    Skipped skipped;
    const auto items = collect(input, skipped, call);
    Json::Array list;
    list.reserve(items.size());
    Meter meter(call, items.size());
    for (const auto& item : items) {
        web::stopIfAsked(call);
        auto value = itemJson(item);
        if (input["taken"].asBool() && !item.entry.folder() && !item.entry.cloud()) value.asObject().emplace_back("taken", shotDate(item.path));
        list.push_back(std::move(value));
        meter.add(1);
    }
    return Json::Object{{"items", std::move(list)}, {"skipped", skipped.json()}};
}

void Meter::add(std::uint64_t amount) {
    done_ += amount;
    const auto now = GetTickCount64();
    if (now - shown_ < 100 || !call_.progress) return;
    shown_ = now;
    call_.progress(Json::Object{{"done", done_}, {"total", total_}, {"path", narrow(path_)}});
}

WinHandle openForReading(const std::wstring& path) {
    WinHandle file(CreateFileW(extended(path).c_str(), GENERIC_READ, shareAll, nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr));
    if (!file) fail(GetLastError(), path);
    return file;
}

std::size_t readSome(HANDLE file, std::span<std::uint8_t> buffer, const std::wstring& path) {
    std::size_t done = 0;
    while (done < buffer.size()) {
        DWORD count = 0;
        if (!ReadFile(file, buffer.data() + done, static_cast<DWORD>(std::min<std::size_t>(buffer.size() - done, 1 << 24)), &count, nullptr)) fail(GetLastError(), path);
        if (!count) break;
        done += count;
    }
    return done;
}

std::uint64_t sizeOf(HANDLE file, const std::wstring& path) {
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(file, &size)) fail(GetLastError(), path);
    return static_cast<std::uint64_t>(size.QuadPart);
}

std::int64_t difference(const std::wstring& left, const std::wstring& right, Meter& meter, const web::Call& call) {
    const auto a = openForReading(left), b = openForReading(right);
    std::vector<std::uint8_t> first(1 << 20), second(1 << 20);
    meter.at(left);
    for (std::uint64_t at = 0;;) {
        web::stopIfAsked(call);
        const auto x = readSome(a.get(), first, left), y = readSome(b.get(), second, right);
        const auto common = std::min(x, y);
        const auto found = std::mismatch(first.begin(), first.begin() + static_cast<std::ptrdiff_t>(common), second.begin()).first - first.begin();
        if (static_cast<std::size_t>(found) < common || x != y) return static_cast<std::int64_t>(at + static_cast<std::uint64_t>(found));
        if (!x) return -1;
        at += x;
        meter.add(x);
    }
}

void needSpace(const std::wstring& folder, std::uint64_t bytes) {
    ULARGE_INTEGER free{};
    if (GetDiskFreeSpaceExW(extended(joined(folder, L"")).c_str(), &free, nullptr, nullptr) && free.QuadPart < bytes) throw web::ToolError("files.error.space");
}

struct SafeOutput::Marker : TempMarker {
    using TempMarker::TempMarker;
};

std::string randomName() {
    std::array<std::uint8_t, 8> bytes{};
    if (BCryptGenRandom(nullptr, bytes.data(), static_cast<ULONG>(bytes.size()), BCRYPT_USE_SYSTEM_PREFERRED_RNG) < 0) throw web::ToolError("tools.error.failed", "BCryptGenRandom");
    return hex(bytes);
}

SafeOutput::SafeOutput(std::wstring target) : target_(std::move(target)) {
    if (exists(target_)) throw web::ToolError("files.error.exists", narrow(nameOf(target_)));
    temporary_ = joined(folderOf(target_), L".mt-" + wide(randomName()) + L".tmp");
    marker_ = std::make_unique<Marker>(temporary_);
    file_.reset(CreateFileW(extended(temporary_).c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr));
    if (!file_) {
        const auto code = GetLastError();
        marker_->release();
        fail(code, target_);
    }
}

SafeOutput::~SafeOutput() {
    if (!committed_) withdraw();
}

void SafeOutput::write(std::span<const std::uint8_t> bytes) {
    while (!bytes.empty()) {
        DWORD count = 0;
        if (!WriteFile(file_.get(), bytes.data(), static_cast<DWORD>(std::min<std::size_t>(bytes.size(), 1 << 24)), &count, nullptr)) fail(GetLastError(), target_);
        bytes = bytes.subspan(count);
    }
}

void SafeOutput::close() {
    if (!file_) return;
    if (!FlushFileBuffers(file_.get())) fail(GetLastError(), target_);
    file_.reset();
}

void SafeOutput::commit() {
    close();
    if (!MoveFileExW(extended(temporary_).c_str(), extended(target_).c_str(), MOVEFILE_WRITE_THROUGH)) fail(GetLastError(), target_);
    committed_ = true;
    marker_->release();
}

void SafeOutput::withdraw() {
    file_.reset();
    if (DeleteFileW(extended(committed_ ? target_ : temporary_).c_str()) || GetLastError() == ERROR_FILE_NOT_FOUND) marker_->release();
    committed_ = true;
}

std::string hex(std::span<const std::uint8_t> bytes) {
    std::string text;
    text.reserve(bytes.size() * 2);
    for (const auto byte : bytes) {
        text += "0123456789abcdef"[byte >> 4];
        text += "0123456789abcdef"[byte & 15];
    }
    return text;
}

Hasher::Hasher(std::string_view algorithm) {
    BCRYPT_ALG_HANDLE kind = nullptr;
    if (algorithm == "md5") kind = BCRYPT_MD5_ALG_HANDLE, size_ = 16;
    else if (algorithm == "sha1") kind = BCRYPT_SHA1_ALG_HANDLE, size_ = 20;
    else if (algorithm == "sha256") kind = BCRYPT_SHA256_ALG_HANDLE, size_ = 32;
    else if (algorithm == "sha384") kind = BCRYPT_SHA384_ALG_HANDLE, size_ = 48;
    else if (algorithm == "sha512") kind = BCRYPT_SHA512_ALG_HANDLE, size_ = 64;
    else throw web::ToolError("tools.error.input", std::string(algorithm));
    if (BCryptCreateHash(kind, &hash_, nullptr, 0, nullptr, 0, 0) < 0) throw web::ToolError("tools.error.failed", "BCryptCreateHash");
}

Hasher::~Hasher() { if (hash_) BCryptDestroyHash(hash_); }

void Hasher::add(std::span<const std::uint8_t> bytes) {
    if (BCryptHashData(hash_, const_cast<PUCHAR>(bytes.data()), static_cast<ULONG>(bytes.size()), 0) < 0) throw web::ToolError("tools.error.failed", "BCryptHashData");
}

std::string Hasher::finish() {
    std::array<std::uint8_t, 64> value{};
    if (BCryptFinishHash(hash_, value.data(), static_cast<ULONG>(size_), 0) < 0) throw web::ToolError("tools.error.failed", "BCryptFinishHash");
    return hex(std::span(value).first(size_));
}

void addSave(web::Module& module, const std::string& tool) {
    module.operations[tool + ".save"] = [](const Json& input, web::Call&) {
        const auto path = pathFrom(input["path"]);
        if (systemPlace(path, Care::Change)) throw web::ToolError("files.error.system");
        std::string error;
        if (!writeFileAtomic(std::filesystem::path(extended(path)), (input["mark"].asBool() ? "\xEF\xBB\xBF" : "") + input["text"].asString(), &error)) throw web::ToolError("tools.error.io", error);
        return Json();
    };
}

}
