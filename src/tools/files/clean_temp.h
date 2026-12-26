#pragma once

#include "common.h"

namespace mt::files {

struct TempPlace {
    std::string id;
    std::vector<std::wstring> folders;
    std::vector<std::wstring> prefixes;
};

struct TempHooks {
    std::function<std::vector<TempPlace>()> places;
    std::function<std::pair<std::uint64_t, std::uint64_t>()> binSize;
    std::function<bool()> emptyBin;
};
TempHooks& tempHooks();
bool plausibleTemp(const std::wstring& path);

}
