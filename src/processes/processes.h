#pragma once

#include "shared/win_handle.h"

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace mt::processes {

struct Process {
    DWORD id = 0, parent = 0, session = 0;
    std::int64_t created = 0;
    std::uint64_t memory = 0;
    std::wstring name;
};

struct Windows {
    std::vector<HWND> closable;
    std::vector<std::wstring> titles;
    std::wstring title;
};

struct Services {
    bool known = false;
    std::map<DWORD, std::vector<std::wstring>> names;
};

std::map<DWORD, Process> snapshot();
std::map<DWORD, Windows> windows();
Services services();
std::int64_t startOf(HANDLE process);
std::wstring imagePath(HANDLE process);
std::wstring descriptionOf(const std::wstring& path);
int askToClose(DWORD process);

}
