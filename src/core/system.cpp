#include "system.h"

#include "log.h"
#include "strings.h"
#include "win_handle.h"

#include <psapi.h>

#include <array>
#include <vector>

namespace mt::core {
namespace {

std::optional<DWORD> integrity(HANDLE process) {
    HANDLE token = nullptr;
    if (!OpenProcessToken(process, TOKEN_QUERY, &token)) return std::nullopt;
    const WinHandle owned(token);
    alignas(TOKEN_MANDATORY_LABEL) std::array<BYTE, 256> data{};
    DWORD size = 0;
    if (!GetTokenInformation(token, TokenIntegrityLevel, data.data(), static_cast<DWORD>(data.size()), &size)) {
        return std::nullopt;
    }
    const auto sid = reinterpret_cast<const TOKEN_MANDATORY_LABEL*>(data.data())->Label.Sid;
    return *GetSidSubAuthority(sid, *GetSidSubAuthorityCount(sid) - 1);
}

constexpr wchar_t autostartValue[] = L"MultiTool";

LSTATUS readAutostart(const wchar_t* keyPath, std::wstring& value) {
    value.assign(1024, L'\0');
    for (;;) {
        DWORD bytes = static_cast<DWORD>(value.size() * sizeof(wchar_t));
        const LSTATUS status = RegGetValueW(HKEY_CURRENT_USER, keyPath, autostartValue, RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ,
            nullptr, value.data(), &bytes);
        if (status == ERROR_MORE_DATA && value.size() < 65536) {
            value.resize(value.size() * 2);
            continue;
        }
        value.resize(status == ERROR_SUCCESS ? wcsnlen(value.data(), value.size()) : 0);
        return status;
    }
}

std::wstring_view commandExecutable(std::wstring_view command) {
    const auto start = command.find_first_not_of(L" \t");
    if (start == command.npos) return {};
    command.remove_prefix(start);
    if (command.front() == L'"') {
        command.remove_prefix(1);
        return command.substr(0, command.find(L'"'));
    }
    return command.substr(0, command.find_last_not_of(L" \t") + 1);
}

struct WindowQuery {
    DWORD pid;
    const wchar_t* className;
    HWND result = nullptr;
};

BOOL CALLBACK findWindow(HWND window, LPARAM data) {
    auto& query = *reinterpret_cast<WindowQuery*>(data);
    if (windowProcess(window) != query.pid) return TRUE;
    if (query.className) {
        wchar_t name[128]{};
        if (!GetClassNameW(window, name, static_cast<int>(std::size(name))) || wcscmp(name, query.className)) return TRUE;
    } else if (GetWindow(window, GW_OWNER)) {
        return TRUE;
    }
    query.result = window;
    return FALSE;
}

}

TargetProcess inspectProcess(DWORD process) {
    TargetProcess result{process, {}, false};
    if (!process || process == GetCurrentProcessId()) return result;
    const WinHandle handle(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, process));
    if (!handle) return result;
    std::wstring path(32768, L'\0');
    DWORD size = static_cast<DWORD>(path.size());
    if (!QueryFullProcessImageNameW(handle.get(), 0, path.data(), &size)) return result;
    path.resize(size);
    result.name = std::filesystem::path(path).filename().wstring();
    static const auto ownIntegrity = integrity(GetCurrentProcess());
    const auto otherIntegrity = integrity(handle.get());
    result.acceptsReplay = ownIntegrity && otherIntegrity && *otherIntegrity <= *ownIntegrity;
    return result;
}

PointerTarget pointerTarget(POINT point) {
    const HWND hit = WindowFromPoint(point);
    if (!hit) return {};
    return {GetAncestor(hit, GA_ROOT), windowProcess(hit)};
}

DWORD windowProcess(HWND window) {
    DWORD pid = 0;
    if (window) GetWindowThreadProcessId(window, &pid);
    return pid;
}

HWND processWindow(DWORD process, const wchar_t* className) {
    if (!process) return nullptr;
    WindowQuery query{process, className};
    EnumWindows(findWindow, reinterpret_cast<LPARAM>(&query));
    return query.result;
}

bool grantForeground(HANDLE process) {
    const DWORD id = GetProcessId(process);
    if (AllowSetForegroundWindow(id)) return true;
    INPUT input{};
    input.type = INPUT_MOUSE;
    if (SendInput(1, &input, sizeof(input)) == 1 && AllowSetForegroundWindow(id)) return true;
    logEvent("core.foreground_denied", GetLastError());
    return false;
}

DWORD setAutostart(bool enabled, const std::filesystem::path& executable, const wchar_t* keyPath) {
    if (!enabled) {
        std::wstring current;
        const LSTATUS read = readAutostart(keyPath, current);
        if (read == ERROR_FILE_NOT_FOUND || read == ERROR_PATH_NOT_FOUND || read == ERROR_UNSUPPORTED_TYPE) return ERROR_SUCCESS;
        if (read != ERROR_SUCCESS) return static_cast<DWORD>(read);
        if (!equalsIgnoreCase(commandExecutable(current), executable.native())) return ERROR_SUCCESS;
        return static_cast<DWORD>(RegDeleteKeyValueW(HKEY_CURRENT_USER, keyPath, autostartValue));
    }
    HKEY key = nullptr;
    const LSTATUS opened = RegCreateKeyExW(HKEY_CURRENT_USER, keyPath, 0, nullptr, 0, KEY_SET_VALUE,
        nullptr, &key, nullptr);
    if (opened != ERROR_SUCCESS) return static_cast<DWORD>(opened);
    const std::wstring value = L'"' + executable.native() + L'"';
    const LSTATUS status = RegSetValueExW(key, autostartValue, 0, REG_SZ, reinterpret_cast<const BYTE*>(value.c_str()),
        static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t)));
    RegCloseKey(key);
    return static_cast<DWORD>(status);
}

std::optional<std::uint64_t> privateWorkingSet() {
    PROCESS_MEMORY_COUNTERS_EX2 counters{};
    counters.cb = sizeof(counters);
    if (K32GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&counters), counters.cb) &&
        counters.PrivateWorkingSetSize) {
        return counters.PrivateWorkingSetSize;
    }
    SYSTEM_INFO system{};
    GetSystemInfo(&system);
    std::vector<ULONG_PTR> buffer(4096);
    while (!K32QueryWorkingSet(GetCurrentProcess(), buffer.data(), static_cast<DWORD>(buffer.size() * sizeof(ULONG_PTR)))) {
        if (GetLastError() != ERROR_BAD_LENGTH || buffer.size() >= 1024 * 1024) return std::nullopt;
        buffer.resize(buffer.size() * 2);
    }
    const auto* info = reinterpret_cast<const PSAPI_WORKING_SET_INFORMATION*>(buffer.data());
    std::uint64_t pages = 0;
    for (ULONG_PTR i = 0; i < info->NumberOfEntries; ++i) {
        if (!info->WorkingSetInfo[i].Shared) ++pages;
    }
    return pages * system.dwPageSize;
}

void consoleOutput(std::string_view output) {
    HANDLE console = GetStdHandle(STD_OUTPUT_HANDLE);
    if (!console || console == INVALID_HANDLE_VALUE) {
        AttachConsole(ATTACH_PARENT_PROCESS);
        console = GetStdHandle(STD_OUTPUT_HANDLE);
    }
    DWORD written = 0;
    if (console && console != INVALID_HANDLE_VALUE) {
        WriteFile(console, output.data(), static_cast<DWORD>(output.size()), &written, nullptr);
    }
}

}
