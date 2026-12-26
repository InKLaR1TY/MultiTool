#include "processes.h"

#include <winternl.h>

#include <algorithm>
#include <mutex>
#include <string_view>

namespace mt::processes {
namespace {

constexpr NTSTATUS tooSmall = static_cast<NTSTATUS>(0xC0000004L);

struct Running {
    ULONG next, threads;
    LARGE_INTEGER privateMemory;
    ULONG faults, mostThreads;
    ULONGLONG cycles;
    LARGE_INTEGER created, user, kernel;
    UNICODE_STRING image;
    LONG priority;
    HANDLE id, parent;
    ULONG handles, session;
};

std::wstring readDescription(const std::wstring& path) {
    DWORD unused = 0;
    const auto size = GetFileVersionInfoSizeW(path.c_str(), &unused);
    std::vector<BYTE> data(size);
    if (!size || !GetFileVersionInfoW(path.c_str(), 0, size, data.data())) return {};
    struct Language { WORD language, page; };
    Language* languages = nullptr;
    UINT bytes = 0;
    if (!VerQueryValueW(data.data(), L"\\VarFileInfo\\Translation", reinterpret_cast<void**>(&languages), &bytes)) return {};
    for (UINT i = 0; i < bytes / sizeof(Language); ++i) {
        wchar_t key[64]{};
        swprintf_s(key, L"\\StringFileInfo\\%04x%04x\\FileDescription", languages[i].language, languages[i].page);
        wchar_t* text = nullptr;
        UINT length = 0;
        if (!VerQueryValueW(data.data(), key, reinterpret_cast<void**>(&text), &length) || !length) continue;
        std::wstring name(text, wcsnlen(text, std::min(length, 120u)));
        while (!name.empty() && name.back() == L' ') name.pop_back();
        if (!name.empty()) return name;
    }
    return {};
}

bool ordinary(HWND window) {
    if (!IsWindowVisible(window) || GetWindow(window, GW_OWNER) || window == GetShellWindow()) return false;
    wchar_t name[64]{};
    GetClassNameW(window, name, 64);
    return std::wstring_view(name) != L"ConsoleWindowClass";
}

}

std::map<DWORD, Process> snapshot() {
    std::vector<std::uint8_t> data(1 << 20);
    NTSTATUS status = tooSmall;
    for (int attempt = 0; attempt < 8 && status == tooSmall; ++attempt) {
        ULONG size = 0;
        status = NtQuerySystemInformation(SystemProcessInformation, data.data(), static_cast<ULONG>(data.size()), &size);
        if (status == tooSmall) data.resize(std::max<std::size_t>(size, data.size()) + (1 << 18));
    }
    std::map<DWORD, Process> list;
    if (!NT_SUCCESS(status)) return list;
    for (std::size_t offset = 0; offset + sizeof(Running) <= data.size();) {
        const auto& item = *reinterpret_cast<const Running*>(data.data() + offset);
        const auto id = static_cast<DWORD>(reinterpret_cast<ULONG_PTR>(item.id));
        list[id] = {id, static_cast<DWORD>(reinterpret_cast<ULONG_PTR>(item.parent)), item.session, item.created.QuadPart, static_cast<std::uint64_t>(item.privateMemory.QuadPart),
            item.image.Buffer ? std::wstring(item.image.Buffer, item.image.Length / sizeof(wchar_t)) : std::wstring()};
        if (!item.next) break;
        offset += item.next;
    }
    return list;
}

std::map<DWORD, Windows> windows() {
    std::map<DWORD, Windows> all;
    EnumWindows([](HWND window, LPARAM data) -> BOOL {
        if (!IsWindowVisible(window) || GetWindow(window, GW_OWNER)) return TRUE;
        DWORD process = 0;
        GetWindowThreadProcessId(window, &process);
        auto& mine = (*reinterpret_cast<std::map<DWORD, Windows>*>(data))[process];
        wchar_t text[256]{};
        GetWindowTextW(window, text, 256);
        if (mine.title.empty()) mine.title = text;
        if (!ordinary(window)) return TRUE;
        mine.closable.push_back(window);
        if (*text) mine.titles.emplace_back(text);
        return TRUE;
    }, reinterpret_cast<LPARAM>(&all));
    return all;
}

int askToClose(DWORD process) {
    int asked = 0;
    const auto all = windows();
    const auto found = all.find(process);
    if (found != all.end()) for (const auto window : found->second.closable) {
        DWORD owner = 0;
        GetWindowThreadProcessId(window, &owner);
        if (owner == process && PostMessageW(window, WM_CLOSE, 0, 0)) ++asked;
    }
    return asked;
}

Services services() {
    Services result;
    const auto manager = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_ENUMERATE_SERVICE);
    if (!manager) return result;
    std::vector<BYTE> buffer(256 * 1024);
    DWORD needed = 0, next = 0;
    while (true) {
        DWORD count = 0;
        const bool good = EnumServicesStatusExW(manager, SC_ENUM_PROCESS_INFO, SERVICE_TYPE_ALL, SERVICE_ACTIVE, buffer.data(), static_cast<DWORD>(buffer.size()), &needed, &count, &next, nullptr);
        if (!good && (GetLastError() != ERROR_MORE_DATA || !count)) break;
        const auto* list = reinterpret_cast<const ENUM_SERVICE_STATUS_PROCESSW*>(buffer.data());
        for (DWORD i = 0; i < count; ++i) if (const auto id = list[i].ServiceStatusProcess.dwProcessId) result.names[id].emplace_back(list[i].lpDisplayName);
        if (!good) continue;
        result.known = true;
        break;
    }
    CloseServiceHandle(manager);
    return result;
}

std::int64_t startOf(HANDLE process) {
    FILETIME created{}, ended{}, kernel{}, user{};
    if (!GetProcessTimes(process, &created, &ended, &kernel, &user)) return 0;
    return static_cast<std::int64_t>(created.dwHighDateTime) << 32 | created.dwLowDateTime;
}

std::wstring imagePath(HANDLE process) {
    std::wstring path(32768, L'\0');
    auto size = static_cast<DWORD>(path.size());
    if (!process || !QueryFullProcessImageNameW(process, 0, path.data(), &size)) return {};
    path.resize(size);
    return path;
}

std::wstring descriptionOf(const std::wstring& path) {
    static std::mutex mutex;
    static std::map<std::wstring, std::wstring> known;
    const std::lock_guard lock(mutex);
    if (known.size() > 1024) known.clear();
    const auto [place, fresh] = known.try_emplace(path);
    if (fresh && !path.empty()) place->second = readDescription(path);
    return place->second;
}

}
