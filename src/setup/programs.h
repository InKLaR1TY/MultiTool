#pragma once

#include "package.h"

#include <windows.h>

namespace mt::setup {

struct Running {
    DWORD id = 0;
    std::wstring name;
};

std::vector<Running> runningFrom(const std::filesystem::path& folder);
bool stopPrograms(const std::filesystem::path& folder, const std::function<bool(const std::wstring&)>& wanted, std::string* busy);
void startCore(const std::filesystem::path& folder);

bool saveShortcut(const std::filesystem::path& folder);
void removeShortcut(const std::filesystem::path& folder);
bool registerProgram(const std::filesystem::path& folder, std::string_view version, std::uint64_t bytes, bool english);
void unregisterProgram(const std::filesystem::path& folder);
std::filesystem::path registeredFolder();
std::filesystem::path autostartFolder();
void removeAutostart(const std::filesystem::path& folder);
bool samePath(const std::filesystem::path& left, const std::filesystem::path& right);
bool inside(const std::filesystem::path& folder, const std::filesystem::path& path);

}
