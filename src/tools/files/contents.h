#pragma once

#include "common.h"

namespace mt::files {

struct Target {
    std::wstring path;
    std::string id;
    std::uint64_t size = 0;
    std::int64_t modified = 0;
    bool folder = false;

    bool operator==(const Target&) const = default;
};

struct Contents {
    std::vector<std::wstring> roots;
    std::vector<Target> targets;
    std::uint64_t files = 0, folders = 0, bytes = 0;
    Json::Array problems;
};

Contents contentsOf(const std::vector<std::wstring>& paths, const web::Call& call);

}
