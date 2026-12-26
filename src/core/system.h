#pragma once

#include <windows.h>

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>

namespace mt::core {

struct TargetProcess {
    DWORD id = 0;
    std::wstring name;
    bool acceptsReplay = false;
};

struct PointerTarget {
    HWND window = nullptr;
    DWORD process = 0;
};

TargetProcess inspectProcess(DWORD process);
PointerTarget pointerTarget(POINT point);
DWORD windowProcess(HWND window);
HWND processWindow(DWORD process, const wchar_t* className = nullptr);
bool grantForeground(HANDLE process);
inline constexpr wchar_t autostartKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
DWORD setAutostart(bool enabled, const std::filesystem::path& executable, const wchar_t* keyPath = autostartKey);
std::optional<std::uint64_t> privateWorkingSet();
void consoleOutput(std::string_view output);

}
