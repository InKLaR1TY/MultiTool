#pragma once

#include "common.h"

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace mt::system {

struct ProcessFacts {
    std::uint32_t id = 0;
    bool own = false, critical = false, guarded = false;
    std::wstring name;
    bool shell = false;
};

std::string closeRefusal(const ProcessFacts& facts);
std::map<std::uint32_t, std::wstring> processNames();
Json closeProcess(const Json& input, web::Call& call);
std::uint64_t startOf(HANDLE process);

}
