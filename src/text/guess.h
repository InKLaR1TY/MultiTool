#pragma once

#include <array>
#include <string_view>

namespace mt {

enum class LayoutGuess { No, Maybe, Yes };

enum class TypingLayout { Unknown, English, Russian };

struct LayoutWord {
    std::array<wchar_t, 64> data{};
    std::size_t size = 0;
    std::size_t converted = 0;

    ~LayoutWord();
    void clear();
    std::wstring_view view() const { return {data.data(), size}; }
};

TypingLayout otherLayout(TypingLayout layout);
wchar_t layoutLetter(wchar_t character, TypingLayout source);
LayoutGuess judgeLayout(std::wstring_view typed, TypingLayout source, LayoutWord& result);
bool guessLayout(std::wstring_view typed, TypingLayout source, LayoutWord& result);

}
