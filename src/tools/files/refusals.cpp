#include "refusals.h"

#include "shared/paths.h"

#include <shlobj.h>
#include <winternl.h>

#include <algorithm>
#include <utility>

namespace mt::files {
namespace {

constexpr NTSTATUS deletePending = static_cast<NTSTATUS>(0xC0000056L);

struct Attempt {
    DWORD code = ERROR_SUCCESS;
    bool pending = false;
};

Attempt tryDelete(const std::wstring& path) {
    static const auto last = reinterpret_cast<NTSTATUS(NTAPI*)()>(reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetLastNtStatus")));
    const WinHandle file(CreateFileW(extended(path).c_str(), DELETE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
        FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_OPEN_NO_RECALL, nullptr));
    if (file) return {};
    return {GetLastError(), last && last() == deletePending};
}

bool touches(const std::wstring& path, const std::wstring& place) { return !place.empty() && (inside(path, place) || inside(place, path)); }

const std::vector<std::wstring>& settingsFolders() {
    static const auto list = [] {
        std::vector<std::wstring> found;
        for (const auto& id : {FOLDERID_LocalAppData, FOLDERID_RoamingAppData, FOLDERID_LocalAppDataLow}) {
            PWSTR text = nullptr;
            if (SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &text)))
                for (const auto name : {L"Microsoft", L"Packages", L"Programs", L"Temp"}) found.push_back(joined(text, name));
            CoTaskMemFree(text);
        }
        return found;
    }();
    return list;
}

const std::vector<std::wstring>& secretFolders() {
    static const auto list = [] {
        std::vector<std::wstring> found;
        const auto add = [&](const KNOWNFOLDERID& id, std::initializer_list<const wchar_t*> names) {
            PWSTR text = nullptr;
            if (SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &text))) for (const auto name : names) found.push_back(joined(text, name));
            CoTaskMemFree(text);
        };
        for (const auto& id : {FOLDERID_LocalAppData, FOLDERID_RoamingAppData}) add(id, {L"Microsoft\\Protect", L"Microsoft\\Credentials", L"Microsoft\\Crypto", L"Microsoft\\Vault"});
        add(FOLDERID_LocalAppData, {L"Microsoft\\Windows"});
        add(FOLDERID_Profile, {L".ssh", L".gnupg"});
        for (std::size_t i = 0, count = found.size(); i < count; ++i) found.push_back(realPath(found[i]));
        return found;
    }();
    return list;
}

bool ownPlace(const std::wstring& path) {
    const auto any = [](const std::filesystem::path& place, const auto& test) { return test(place.native()) || test(realPath(place.native())); };
    const auto holds = [&](const std::wstring& place) { return inside(place, path); };
    const auto within = [&](const std::wstring& place) { return inside(path, place); };
    const auto both = [&](const std::wstring& place) { return touches(path, place); };
    if (any(executableDir(), holds) || any(homeDir(), holds)) return true;
    if (any(mediaDir(false), within) || any(mediaDir(true), within)) return false;
    return any(executableDir(), within) || any(dataDir(), both) || any(localDataDir(), both);
}

}

std::optional<std::string> neverDelete(const std::wstring& path) {
    for (const auto& place : {path, realPath(path)}) {
        if (place.size() <= 3) return "files.error.drive";
        if (ownPlace(place)) return "files.error.own_place";
        for (const auto* list : {&std::as_const(knownFolders()), &settingsFolders()})
            if (std::ranges::any_of(*list, [&](const auto& known) { return inside(known, place); })) return "files.error.known";
        if (std::ranges::any_of(secretFolders(), [&](const auto& known) { return touches(place, known); })) return "files.error.secret";
    }
    if (systemPlace(path, Care::Change)) return "files.error.system";
    return std::nullopt;
}

DWORD deletable(const std::wstring& path) {
    const auto attempt = tryDelete(path);
    return attempt.pending ? ERROR_SHARING_VIOLATION : attempt.code;
}

bool busy(const std::wstring& path) {
    const auto code = deletable(path);
    return code == ERROR_SHARING_VIOLATION || code == ERROR_LOCK_VIOLATION;
}

std::vector<std::string> refusalsOf(const std::wstring& path) {
    std::vector<std::string> reasons;
    const auto attempt = tryDelete(path);
    if (attempt.pending) return {"pending"};
    const auto state = presence(path);
    if (state == ERROR_FILE_NOT_FOUND) return {"gone"};
    if (const auto place = neverDelete(path)) reasons.push_back(place->substr(place->rfind('.') + 1));
    if (networkPlace(path)) reasons.emplace_back("network");
    if (const auto entry = describe(path); entry && !entry->folder() && (entry->attributes & FILE_ATTRIBUTE_READONLY)) reasons.emplace_back("readonly");
    if (attempt.code == ERROR_ACCESS_DENIED) reasons.emplace_back("denied");
    if (attempt.code == ERROR_SHARING_VIOLATION || attempt.code == ERROR_LOCK_VIOLATION) reasons.emplace_back("busy");
    if (path.size() >= MAX_PATH) reasons.emplace_back("long");
    if (const auto name = nameOf(path); !name.empty() && (name.back() == L'.' || name.back() == L' ')) reasons.emplace_back("ending");
    return reasons;
}

}
