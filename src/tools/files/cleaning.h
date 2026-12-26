#pragma once

#include "common.h"

namespace mt::files {

struct Known {
    std::wstring path;
    std::uint64_t size = 0;
    std::int64_t modified = 0;
};
std::vector<Known> knownFrom(const Json& list);
std::optional<std::string> changedSince(const Known& file);
Json recycleKnown(const std::vector<Known>& files, web::Call& call);
bool sameFile(const std::wstring& left, const std::wstring& right);

}
