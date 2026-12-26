#pragma once

#include "geometry.h"

namespace mt {

struct SearchEntry {
    MenuPath path;
    std::wstring title, alternate, secondary;
    std::vector<std::wstring> keywords;
    int recent = 0;
};

struct SearchMatch {
    std::size_t index;
    int rank;
    std::vector<unsigned> emphasis;
};

std::wstring lowerText(std::wstring_view text);
std::vector<SearchMatch> searchActions(std::wstring_view query, const std::vector<SearchEntry>& entries);

}

