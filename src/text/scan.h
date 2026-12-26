#pragma once

#include "detail.h"

namespace mt::text_detail {

struct Span {
    std::size_t start = 0;
    std::size_t end = 0;
};

struct Link : Span {
    bool bare = false;
};

struct NumberToken {
    std::size_t length = 0;
    std::string value;
    bool chained = false;
};

NumberToken scanNumber(std::wstring_view input);
std::vector<Span> findNumbers(std::wstring_view input);
std::vector<Link> findUrls(std::wstring_view input);
std::vector<Span> findEmails(std::wstring_view input);
std::vector<Span> findPhones(std::wstring_view input);
std::vector<Link> findPaths(std::wstring_view input);
std::vector<Link> findReferences(std::wstring_view input);
bool oneOf(std::wstring_view list, std::wstring_view value);

}
