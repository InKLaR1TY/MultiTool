#pragma once

#include "common.h"

namespace mt::files {

std::string nameProblem(std::wstring_view name);

struct Change {
    std::wstring from, to;
};
std::vector<std::string> changeProblems(const std::vector<Change>& changes);

struct Outcome {
    std::vector<std::string> paths;
    Json::Array failed;
    std::size_t done = 0;
    bool cancelled = false;
};
Outcome renameAll(const std::vector<Change>& changes, Journal& journal, const web::Call& call);

}
