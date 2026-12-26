#pragma once

#include <string>
#include <string_view>

namespace mt::formats::detail {

struct NamedEntity {
    std::string_view name;
    char32_t first;
    char32_t second;
    bool withoutSemicolon;
};

const NamedEntity* findEntity(std::string_view name);
const NamedEntity* longestLegacyEntity(std::string_view text);
std::string decodeHtmlText(std::string_view text, bool attribute);
std::size_t decodeEntityAt(std::string_view text, std::size_t position, bool attribute, std::string& output);

}
