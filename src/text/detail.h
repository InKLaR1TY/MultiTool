#pragma once

#include "text.h"

namespace mt::text_detail {

constexpr bool latin(wchar_t ch) {
    return (ch >= L'a' && ch <= L'z') || (ch >= L'A' && ch <= L'Z');
}

constexpr bool russian(wchar_t ch) {
    return (ch >= L'А' && ch <= L'я') || ch == L'ё' || ch == L'Ё';
}

constexpr bool digit(wchar_t ch) { return ch >= L'0' && ch <= L'9'; }
constexpr bool surrogate(wchar_t ch) { return ch >= 0xd800 && ch <= 0xdfff; }

wchar_t lower(wchar_t ch);
wchar_t upper(wchar_t ch);
bool letter(wchar_t ch);
bool mark(wchar_t ch);
inline bool uppercase(wchar_t ch) { return ch != lower(ch); }
inline bool lowercase(wchar_t ch) { return ch != upper(ch); }
inline bool word(wchar_t ch) { return letter(ch) || digit(ch) || mark(ch); }
std::wstring lowered(std::wstring_view input);

constexpr bool space(wchar_t ch) {
    return ch == L' ' || (ch >= L'\t' && ch <= L'\r') || ch == 0x85 || ch == 0xa0 ||
        ch == 0x1680 || (ch >= 0x2000 && ch <= 0x200a) || ch == 0x2028 || ch == 0x2029 ||
        ch == 0x202f || ch == 0x205f || ch == 0x3000;
}

constexpr std::wstring_view trim(std::wstring_view input) {
    while (!input.empty() && space(input.front())) input.remove_prefix(1);
    while (!input.empty() && space(input.back())) input.remove_suffix(1);
    return input;
}

inline ActionResult failure(std::string key) {
    return {false, {}, std::move(key), {}};
}

inline ActionResult success(std::string value) {
    return {true, std::move(value), {}, {}};
}

ActionResult numberWords(std::wstring_view input, bool money, bool english);

}
