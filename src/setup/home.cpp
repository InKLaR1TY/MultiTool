#include "home.h"

#include "digest.h"
#include "exchange.h"
#include "formats/io.h"
#include "programs.h"
#include "shared/paths.h"
#include "shared/settings.h"
#include "shared/strings.h"

#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>

#include <algorithm>
#include <ranges>

namespace mt::setup {
namespace {

constexpr wchar_t partialEnd[] = L".multitool-partial";

struct Copying {
    std::stop_token stop;
    const Bytes* progress;
    std::uint64_t reported;
};

DWORD CALLBACK copied(LARGE_INTEGER, LARGE_INTEGER done, LARGE_INTEGER, LARGE_INTEGER, DWORD, DWORD, HANDLE, HANDLE, LPVOID context) {
    auto& state = *static_cast<Copying*>(context);
    if (*state.progress) (*state.progress)(static_cast<std::uint64_t>(done.QuadPart) - state.reported);
    state.reported = static_cast<std::uint64_t>(done.QuadPart);
    return state.stop.stop_requested() ? PROGRESS_CANCEL : PROGRESS_CONTINUE;
}

std::string shown(const std::filesystem::path& path) { return wideToUtf8(path.native()).value_or(""); }

bool emptyFolder(const std::filesystem::path& folder) {
    std::error_code error;
    return !std::filesystem::exists(folder, error) || (std::filesystem::is_directory(folder, error) && std::filesystem::is_empty(folder, error) && !error);
}

void ensure(const std::filesystem::path& folder) {
    std::error_code error;
    std::filesystem::create_directories(folder, error);
    if (error) throw Failure{"setup.error.write", shown(folder) + " (" + std::to_string(error.value()) + ")"};
}

std::filesystem::path partialOf(const std::filesystem::path& folder) {
    auto partial = folder;
    partial += partialEnd;
    std::error_code error;
    std::filesystem::remove_all(formats::longPath(partial), error);
    if (error) throw Failure{"setup.error.write", shown(partial)};
    return partial;
}

void place(const std::filesystem::path& partial, const std::filesystem::path& folder, const std::function<bool()>& accept) {
    RemoveDirectoryW(formats::longPath(folder).c_str());
    const bool placed = MoveFileExW(formats::longPath(partial).c_str(), formats::longPath(folder).c_str(), MOVEFILE_WRITE_THROUGH);
    if (placed && accept()) return;
    const auto code = GetLastError();
    if (placed) MoveFileExW(formats::longPath(folder).c_str(), formats::longPath(partial).c_str(), MOVEFILE_WRITE_THROUGH);
    std::error_code ignored;
    std::filesystem::remove_all(formats::longPath(partial), ignored);
    if (placed) throw Failure{"setup.error.registry", shown(folder)};
    throw Failure{"setup.error.write", shown(folder) + " (" + std::to_string(code) + ")"};
}

bool legacyUsed() {
    std::error_code error;
    return !savedHome() && std::filesystem::exists(legacyDataDir(false) / L"settings.json", error);
}

std::filesystem::path realPath(const std::filesystem::path& path) {
    std::error_code error;
    auto result = std::filesystem::weakly_canonical(path, error);
    return error ? path : result;
}

bool nested(const std::filesystem::path& left, const std::filesystem::path& right) {
    const auto first = realPath(left), second = realPath(right);
    return inside(left, right) || inside(right, left) || inside(first, second) || inside(second, first);
}

std::filesystem::path existing(std::filesystem::path place) {
    std::error_code error;
    while (!std::filesystem::exists(place, error) && place.has_relative_path()) place = place.parent_path();
    return place;
}

std::wstring volumeOf(const std::filesystem::path& path) {
    std::wstring volume(1024, L'\0');
    if (!GetVolumePathNameW(existing(path).c_str(), volume.data(), static_cast<DWORD>(volume.size()))) return {};
    volume.resize(wcsnlen(volume.data(), volume.size()));
    return volume;
}

void needSpace(const std::filesystem::path& target, std::uint64_t bytes) {
    ULARGE_INTEGER space{};
    if (GetDiskFreeSpaceExW(existing(target).c_str(), &space, nullptr, nullptr) && space.QuadPart < bytes + (50ull << 20))
        throw Failure{"setup.error.space", shown(target)};
}

void store(const std::filesystem::path& home) {
    if (!saveHome(home)) throw Failure{"setup.error.registry", shown(home)};
}

void repointFolders(const std::filesystem::path& from, const std::filesystem::path& to) {
    auto settings = Settings::load();
    std::string error;
    const bool saved = settings.update([&](Json& root) {
        for (const auto* name : {"folder", "recordFolder"}) {
            const std::filesystem::path saved = utf8ToWide(root["screen"][name].asString()).value_or(L"");
            if (!saved.empty() && inside(from, saved)) root["screen"][name] = shown(to / saved.lexically_normal().lexically_relative(from.lexically_normal()));
        }
    }, &error);
    if (!saved) throw Failure{"setup.error.settings", error};
}

}

namespace {

std::filesystem::path knownPlace(const KNOWNFOLDERID& id) {
    PWSTR value = nullptr;
    std::filesystem::path path;
    if (SUCCEEDED(SHGetKnownFolderPath(id, KF_FLAG_DONT_VERIFY, nullptr, &value))) path = value;
    CoTaskMemFree(value);
    return path;
}

}

std::string homeProblem(const std::filesystem::path& home, const std::filesystem::path& program) {
    if (!home.is_absolute() || !home.has_relative_path() || !isLocalPath(home.native())) return "setup.error.home_local";
    if (samePath(home, program) || inside(realPath(home), realPath(program))) return "setup.error.home_program";
    const auto real = realPath(home);
    for (const auto& id : {FOLDERID_Windows, FOLDERID_ProgramFiles}) {
        const auto folder = knownPlace(id);
        if (!folder.empty() && inside(folder, real)) return "setup.error.home_system";
    }
    for (const auto& id : {FOLDERID_Windows, FOLDERID_ProgramFiles, FOLDERID_Profile, FOLDERID_Documents, FOLDERID_Desktop, FOLDERID_Pictures, FOLDERID_Videos,
        FOLDERID_Music, FOLDERID_Downloads, FOLDERID_LocalAppData, FOLDERID_RoamingAppData, FOLDERID_SkyDrive}) {
        const auto folder = knownPlace(id);
        if (!folder.empty() && (inside(home, folder) || inside(real, realPath(folder)))) return "setup.error.home_system";
    }
    return ownHome(home) || emptyFolder(home) ? std::string() : "setup.error.home_busy";
}

bool ownHome(const std::filesystem::path& home) {
    std::error_code error;
    if (std::filesystem::exists(home / L"Data" / L"settings.json", error)) return true;
    if (const auto saved = savedHome(); saved && samePath(*saved, home)) return true;
    std::filesystem::directory_iterator item(home, error), end;
    if (error || item == end) return false;
    for (; !error && item != end; item.increment(error)) if (item->path().filename() != std::wstring(L"Data") + partialEnd) return false;
    return !error;
}

void takeLegacy(const std::filesystem::path& roaming, const std::filesystem::path& local, const std::filesystem::path& data,
    const std::function<bool()>& accept, std::stop_token stop, const Bytes& progress) {
    const std::vector<std::wstring> passing{L"studio-webview", L"jobs", L"converting", L"settings.lock"};
    const auto partial = partialOf(data);
    const auto first = copyTree(roaming, partial, stop, progress, passing);
    std::vector<std::filesystem::path> second;
    try {
        second = copyTree(local, partial, stop, progress, passing);
    } catch (...) {
        removeCopied(partial, first);
        throw;
    }
    place(partial, data, accept);
    std::error_code ignored;
    for (const auto& place : {roaming, local}) for (const auto& name : passing) std::filesystem::remove_all(formats::longPath(place / name), ignored);
    removeCopied(roaming, first);
    removeCopied(local, second);
}

std::uint64_t treeSize(const std::filesystem::path& folder) {
    std::uint64_t total = 0;
    std::error_code error;
    for (std::filesystem::recursive_directory_iterator item(formats::longPath(folder), std::filesystem::directory_options::skip_permission_denied, error), end;
        !error && item != end; item.increment(error)) {
        std::error_code ignored;
        if (item->is_regular_file(ignored)) total += item->file_size(ignored);
    }
    return total;
}

std::vector<std::filesystem::path> copyTree(const std::filesystem::path& from, const std::filesystem::path& to, std::stop_token stop, const Bytes& progress,
    const std::vector<std::wstring>& skipped) {
    std::vector<std::filesystem::path> done;
    const auto source = formats::longPath(from), target = formats::longPath(to);
    std::error_code error;
    if (!std::filesystem::is_directory(source, error)) return done;
    ensure(target);
    try {
        for (std::filesystem::recursive_directory_iterator item(source), end; item != end; ++item) {
            const auto name = item->path().lexically_relative(source);
            if (std::ranges::find(skipped, name.native()) != skipped.end()) {
                item.disable_recursion_pending();
                continue;
            }
            const auto attributes = GetFileAttributesW(item->path().c_str());
            if (attributes == INVALID_FILE_ATTRIBUTES) throw Failure{"setup.error.read", shown(name)};
            if (attributes & FILE_ATTRIBUTE_REPARSE_POINT) throw Failure{"setup.error.link", shown(name)};
            if (attributes & FILE_ATTRIBUTE_DIRECTORY) {
                ensure(target / name);
                continue;
            }
            Copying state{stop, &progress, 0};
            BOOL cancel = FALSE;
            if (!CopyFileExW(item->path().c_str(), (target / name).c_str(), copied, &state, &cancel, COPY_FILE_FAIL_IF_EXISTS)) {
                const auto code = GetLastError();
                if (code == ERROR_REQUEST_ABORTED) throw Failure{{}, {}, true};
                throw Failure{code == ERROR_DISK_FULL ? "setup.error.space" : code == ERROR_SHARING_VIOLATION ? "setup.error.busy" : "setup.error.copy",
                    shown(name) + " (" + std::to_string(code) + ")"};
            }
            done.push_back(name);
            if (!flushFile(target / name)) throw Failure{"setup.error.write", shown(name)};
            const auto sum = fileDigest(item->path());
            if (sum.empty() || fileDigest(target / name) != sum) throw Failure{"setup.error.copy", shown(name)};
        }
    } catch (const std::filesystem::filesystem_error& failure) {
        removeCopied(to, done);
        throw Failure{"setup.error.copy", failure.what()};
    } catch (...) {
        removeCopied(to, done);
        throw;
    }
    return done;
}

void removeCopied(const std::filesystem::path& root, const std::vector<std::filesystem::path>& files) {
    const auto base = formats::longPath(root);
    for (const auto& name : files) {
        SetFileAttributesW((base / name).c_str(), FILE_ATTRIBUTE_NORMAL);
        DeleteFileW((base / name).c_str());
    }
    std::vector<std::filesystem::path> folders{base};
    std::error_code error;
    for (std::filesystem::recursive_directory_iterator item(base, error), end; !error && item != end; item.increment(error)) if (item->is_directory()) folders.push_back(item->path());
    for (const auto& folder : folders | std::views::reverse) RemoveDirectoryW(folder.c_str());
}

void moveTree(const std::filesystem::path& from, const std::filesystem::path& to, const std::function<bool()>& accept,
    std::stop_token stop, const Bytes& progress) {
    if (!emptyFolder(to)) throw Failure{"setup.error.home_busy", shown(to)};
    if (nested(from, to)) throw Failure{"setup.error.home_nested", shown(to)};
    ensure(to.parent_path());
    std::error_code error;
    if (!std::filesystem::exists(from, error)) {
        ensure(to);
        if (!accept()) throw Failure{"setup.error.registry", shown(to)};
        return;
    }
    RemoveDirectoryW(to.c_str());
    if (MoveFileExW(from.c_str(), to.c_str(), MOVEFILE_WRITE_THROUGH)) {
        if (accept()) return;
        MoveFileExW(to.c_str(), from.c_str(), MOVEFILE_WRITE_THROUGH);
        throw Failure{"setup.error.registry", shown(to)};
    }
    needSpace(to, treeSize(from));
    const auto partial = partialOf(to);
    const auto files = copyTree(from, partial, stop, progress);
    place(partial, to, accept);
    removeCopied(from, files);
}

void checkHome(const std::filesystem::path& home) {
    std::error_code error;
    if (legacyUsed()) {
        if (!emptyFolder(home / L"Data")) throw Failure{"setup.error.home_busy", shown(home)};
        return needSpace(home, treeSize(legacyDataDir(false)) + treeSize(legacyDataDir(true)));
    }
    const auto current = savedHome();
    if (!current || samePath(*current, home) || !std::filesystem::exists(*current, error)) return;
    if (!emptyFolder(home)) throw Failure{"setup.error.home_busy", shown(home)};
    if (nested(*current, home)) throw Failure{"setup.error.home_nested", shown(home)};
    if (!samePath(volumeOf(*current), volumeOf(home))) needSpace(home, treeSize(*current));
}

void useHome(const std::filesystem::path& home, std::stop_token stop, const Bytes& progress) {
    const auto saved = savedHome();
    std::error_code error;
    if (legacyUsed()) {
        if (!emptyFolder(home / L"Data")) throw Failure{"setup.error.home_busy", shown(home)};
        ensure(home);
        takeLegacy(legacyDataDir(false), legacyDataDir(true), home / L"Data", [&] { return saveHome(home); }, stop, progress);
        return;
    }
    const auto current = saved.value_or(defaultHome());
    if (saved && !samePath(current, home) && std::filesystem::exists(current, error)) {
        if (!announceHome(home)) throw Failure{"setup.error.registry", shown(home)};
        try {
            moveTree(current, home, [&] { return saveHome(home); }, stop, progress);
        } catch (...) {
            forgetAnnouncedHome();
            throw;
        }
        repointFolders(current, home);
        return;
    }
    ensure(home);
    store(home);
}

bool recycleHome(const std::filesystem::path& home) {
    std::wstring from;
    std::error_code error;
    for (const auto* name : {L"Data", L"Screenshots", L"Recordings"})
        if (std::filesystem::exists(home / name, error)) from += (home / name).native() + L'\0';
    if (!from.empty()) {
        from += L'\0';
        SHFILEOPSTRUCTW operation{};
        operation.wFunc = FO_DELETE;
        operation.pFrom = from.c_str();
        operation.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_WANTNUKEWARNING;
        if (SHFileOperationW(&operation) || operation.fAnyOperationsAborted) return false;
    }
    RemoveDirectoryW(home.c_str());
    return true;
}

}
