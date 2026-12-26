#include "startup.h"

#include "shared/strings.h"
#include "shared/win_handle.h"

#include <winternl.h>

#include <filesystem>

namespace mt::palette {

bool extensionsAllowed(const Settings& settings, bool screenReader) {
    return screenReader || settings.root["menu"]["compatibility"].asBool(false);
}

bool screenReaderRunning() {
    BOOL running = FALSE;
    return SystemParametersInfoW(SPI_GETSCREENREADER, 0, &running, 0) && running;
}

HANDLE coreProcess() {
    using Query = NTSTATUS(NTAPI*)(HANDLE, PROCESSINFOCLASS, PVOID, ULONG, PULONG);
    const auto query = reinterpret_cast<Query>(reinterpret_cast<void*>(
        GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQueryInformationProcess")));
    PROCESS_BASIC_INFORMATION info{};
    if (!query || query(GetCurrentProcess(), ProcessBasicInformation, &info, sizeof(info), nullptr) < 0) return nullptr;
    const auto parent = static_cast<DWORD>(reinterpret_cast<std::uintptr_t>(info.Reserved3));
    WinHandle process(OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, parent));
    std::wstring path(32768, L'\0');
    auto size = static_cast<DWORD>(path.size());
    if (!process || !QueryFullProcessImageNameW(process.get(), 0, path.data(), &size)) return nullptr;
    path.resize(size);
    if (!equalsIgnoreCase(std::filesystem::path(path).filename().native(), L"mt-core.exe")) return nullptr;
    HANDLE result = nullptr;
    DuplicateHandle(GetCurrentProcess(), process.get(), GetCurrentProcess(), &result, 0, FALSE, DUPLICATE_SAME_ACCESS);
    return result;
}

bool blockExtensions() {
    PROCESS_MITIGATION_EXTENSION_POINT_DISABLE_POLICY policy{};
    policy.DisableExtensionPoints = 1;
    return SetProcessMitigationPolicy(ProcessExtensionPointDisablePolicy, &policy, sizeof(policy));
}

}
