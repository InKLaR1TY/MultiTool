#include "entities.h"

#include "detail.h"

#include <algorithm>
#include <array>
#include <iterator>

namespace mt::formats::detail {

namespace {

constexpr NamedEntity entities[]{
#include "html_entities.inc"
};

constexpr std::size_t longestLegacyName = 6;

constexpr std::array<char16_t, 32> windowsControls{0x20AC, 0x81, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021, 0x02C6, 0x2030,
    0x0160, 0x2039, 0x0152, 0x8D, 0x017D, 0x8F, 0x90, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014, 0x02DC, 0x2122, 0x0161,
    0x203A, 0x0153, 0x9D, 0x017E, 0x0178};

char32_t htmlCharacter(std::uint32_t code) {
    if (code == 0 || code > 0x10FFFF || (code >= 0xD800 && code <= 0xDFFF)) return 0xFFFD;
    if (code >= 0x80 && code < 0xA0) return windowsControls[code - 0x80];
    return code;
}

}

const NamedEntity* findEntity(std::string_view name) {
    const auto place = std::lower_bound(std::begin(entities), std::end(entities), name,
        [](const NamedEntity& entity, std::string_view value) { return entity.name < value; });
    return place != std::end(entities) && place->name == name ? place : nullptr;
}

const NamedEntity* longestLegacyEntity(std::string_view text) {
    for (std::size_t length = std::min(text.size(), longestLegacyName); length >= 2; --length) {
        const NamedEntity* entity = findEntity(text.substr(0, length));
        if (entity && entity->withoutSemicolon) return entity;
    }
    return nullptr;
}

std::size_t decodeEntityAt(std::string_view text, std::size_t position, bool attribute, std::string& output) {
    const std::string_view rest = text.substr(position + 1);
    if (rest.starts_with('#')) {
        const bool hexadecimal = rest.size() > 1 && lower(rest[1]) == 'x';
        std::size_t index = hexadecimal ? 2 : 1;
        const std::size_t start = index;
        std::uint32_t code = 0;
        for (; index < rest.size(); ++index) {
            const char letter = lower(rest[index]);
            unsigned digit = 0;
            if (isDigit(letter)) digit = static_cast<unsigned>(letter - '0');
            else if (hexadecimal && letter >= 'a' && letter <= 'f') digit = static_cast<unsigned>(letter - 'a' + 10);
            else break;
            code = std::min<std::uint32_t>(code * (hexadecimal ? 16u : 10u) + digit, 0x110000);
        }
        if (index == start) return 0;
        appendUtf8(output, htmlCharacter(code));
        if (index < rest.size() && rest[index] == ';') ++index;
        return index + 1;
    }
    std::size_t length = 0;
    while (length < rest.size() && length < 40 && isAlnum(rest[length])) ++length;
    if (!length) return 0;
    const NamedEntity* entity = nullptr;
    std::size_t used = 0;
    if (length < rest.size() && rest[length] == ';') {
        entity = findEntity(rest.substr(0, length));
        used = length + 1;
    }
    if (!entity) {
        entity = longestLegacyEntity(rest.substr(0, length));
        if (!entity) return 0;
        used = entity->name.size();
        if (attribute && used < rest.size() && (rest[used] == '=' || isAlnum(rest[used]))) return 0;
    }
    appendUtf8(output, entity->first);
    if (entity->second) appendUtf8(output, entity->second);
    return used + 1;
}

std::string decodeHtmlText(std::string_view text, bool attribute) {
    std::string result;
    result.reserve(text.size());
    std::size_t position = 0;
    while (true) {
        const std::size_t next = text.find('&', position);
        result += text.substr(position, next - position);
        if (next == text.npos) return result;
        const std::size_t used = decodeEntityAt(text, next, attribute, result);
        if (!used) result += '&';
        position = next + std::max<std::size_t>(used, 1);
    }
}

}
