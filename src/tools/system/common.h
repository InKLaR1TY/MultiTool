#pragma once

#include "web/module.h"

#include <filesystem>
#include <string>
#include <string_view>

namespace mt::system {

std::wstring wide(std::string_view text);
std::string narrow(std::wstring_view text);
std::wstring lower(std::wstring text);
std::wstring textOf(const Json& input, std::string_view name, std::size_t limit);
std::string programTitle(const std::filesystem::path& program);
std::wstring processPath(HANDLE process);
bool ownProgram(const std::filesystem::path& program, const std::filesystem::path& folder);
bool ownProgram(const std::filesystem::path& program);
[[noreturn]] void failWindows(std::string key, DWORD code = GetLastError());
void check(HRESULT result, std::string_view step);

}
