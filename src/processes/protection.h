#pragma once

#include "processes.h"

#include <filesystem>
#include <string>

namespace mt::processes {

struct Facts {
    DWORD id = 0;
    std::wstring path;
    bool own = false, critical = false, guarded = false, service = false, stranger = false, elevated = false;
};

bool ownProgram(const std::wstring& path, const std::filesystem::path& folder, const std::filesystem::path& data);
std::string protection(const Facts& facts, const std::wstring& windows);
std::string protection(const Facts& facts);
Facts factsOf(const Process& process, const std::map<DWORD, Process>& all, const Services& services);

}
