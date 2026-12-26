#pragma once

#include "win_handle.h"

#include <filesystem>
#include <string>
#include <vector>

namespace mt {

WinHandle launchProcess(const std::filesystem::path& executable, const std::vector<std::wstring>& arguments,
    std::string* error = nullptr, const std::filesystem::path& workingDir = {}, DWORD flags = 0);
std::wstring quoteArgument(std::wstring_view argument);
std::wstring windowProgram(HWND window);

}
