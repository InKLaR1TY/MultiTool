#pragma once
#include <windows.h>

#include <filesystem>
#include <functional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace mt {

inline constexpr wchar_t modernMenuKey[] = L"MultiTool\\ExplorerMenu";
inline constexpr wchar_t modernMenuClass[] = L"6b1c5b0e-4d63-4a0f-9d2f-0e6f3f7c2a51";

bool modernMenuPossible();
bool modernMenuInstalled();
std::filesystem::path modernMenuProgram();
LSTATUS writeModernItems(HKEY software, const std::filesystem::path& executable, std::string_view language);
LSTATUS removeModernItems(HKEY software);
bool refreshModernMenu(std::string_view language);

std::string modernManifest(std::string_view version);
HRESULT buildModernPackage(const std::filesystem::path& target, const std::filesystem::path& library, const std::filesystem::path& program, std::string_view version,
    std::span<const std::byte> logo);
int installModernPackage(std::wstring_view user, std::span<const std::byte> logo);

struct ModernResult {
    std::string error, detail;
    explicit operator bool() const { return error.empty(); }
};
ModernResult changeModernMenu(bool enabled, HWND owner);

}
