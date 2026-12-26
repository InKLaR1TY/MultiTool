#include "guess.h"
#include "guess_words.h"
#include "layout_words.h"

#include <windows.h>

#include <algorithm>

namespace mt {
namespace {

constexpr std::wstring_view english = LR"(`qwertyuiop[]asdfghjkl;'zxcvbnm,.)";
constexpr std::wstring_view russian = L"ёйцукенгшщзхъфывапролджэячсмитьбю";
constexpr std::wstring_view shifted = LR"(~QWERTYUIOP{}ASDFGHJKL:"ZXCVBNM<>)";
constexpr std::wstring_view upperRussian = L"ЁЙЦУКЕНГШЩЗХЪФЫВАПРОЛДЖЭЯЧСМИТЬБЮ";
static_assert(english.size() == russian.size() && english.size() == shifted.size() && english.size() == upperRussian.size());

constexpr wchar_t lower(wchar_t ch) {
    if (ch >= L'A' && ch <= L'Z') return static_cast<wchar_t>(ch - L'A' + L'a');
    if (ch >= L'А' && ch <= L'Я') return static_cast<wchar_t>(ch - L'А' + L'а');
    return ch == L'Ё' ? L'ё' : ch;
}

constexpr bool letter(wchar_t ch, TypingLayout layout) {
    ch = lower(ch);
    return layout == TypingLayout::Russian ? (ch >= L'а' && ch <= L'я') || ch == L'ё' : ch >= L'a' && ch <= L'z';
}

bool contains(std::wstring_view dictionary, std::wstring_view word) {
    auto at = dictionary.find(word);
    while (at != dictionary.npos) {
        if (at && dictionary[at - 1] == L' ' && at + word.size() < dictionary.size() &&
            dictionary[at + word.size()] == L' ') return true;
        at = dictionary.find(word, at + 1);
    }
    return false;
}

bool codeShape(std::wstring_view word) {
    return word.find(L"..") != word.npos || word.find(L"::") != word.npos ||
        word.ends_with(L".com") || word.ends_with(L".net") || word.ends_with(L".org") ||
        word.ends_with(L".ru") || word.ends_with(L".io") || word.ends_with(L".exe") ||
        word.ends_with(L".cpp") || word.ends_with(L".txt");
}

constexpr std::wstring_view abbreviations = L" rect dib hsv exe src dst str ptr obj cfg btn cmd ctx def env fmt img len lib msg num pkg req res sql tmp url usr var ";

LayoutGuess judge(std::wstring_view before, std::wstring_view after, TypingLayout source, bool unknown) {
    const auto target = otherLayout(source);
    const bool toRussian = target == TypingLayout::Russian;
    const auto wanted = toRussian ? text_detail::autoRussian : text_detail::autoEnglish;
    const auto original = toRussian ? text_detail::autoEnglish : text_detail::autoRussian;
    if (contains(original, before) || (toRussian && contains(abbreviations, before))) return LayoutGuess::No;
    const bool common = contains(wanted, after);
    if (before.size() < 3) return common ? LayoutGuess::Maybe : LayoutGuess::No;
    const auto& words = LayoutWords::shared();
    if (words.knows(before, source)) return common ? LayoutGuess::Maybe : LayoutGuess::No;
    if (toRussian && std::wstring_view(L",.;").find(before.back()) != std::wstring_view::npos) {
        const auto stem = before.substr(0, before.size() - 1);
        if (contains(original, stem) || words.knows(stem, source)) return LayoutGuess::No;
    }
    if (common) return LayoutGuess::Yes;
    std::size_t plain = before.size();
    if (toRussian) {
        const auto outer = [](wchar_t ch) { return !letter(ch, TypingLayout::English); };
        auto core = before;
        while (!core.empty() && outer(core.back())) core.remove_suffix(1);
        while (!core.empty() && outer(core.front())) core.remove_prefix(1);
        if (core.size() > 1 && core.size() != before.size() &&
            (contains(original, core) || contains(abbreviations, core) || (core.size() > 2 && words.knows(core, source)))) return LayoutGuess::No;
        plain = core.size();
    }
    const auto typed = words.cost(before, source), fixed = words.cost(after, target);
    if (!typed || !fixed) return LayoutGuess::No;
    const double gain = *typed - *fixed;
    if (words.knows(after, target)) return before.size() >= 5 || gain > (before.size() == 4 ? 0.0 : 1.0) ? LayoutGuess::Yes : LayoutGuess::Maybe;
    return unknown && plain >= 5 && gain > 1.5 ? LayoutGuess::Yes : LayoutGuess::No;
}

}

LayoutWord::~LayoutWord() { clear(); }

void LayoutWord::clear() {
    SecureZeroMemory(data.data(), sizeof(data));
    size = 0;
    converted = 0;
}

TypingLayout otherLayout(TypingLayout layout) {
    if (layout == TypingLayout::English) return TypingLayout::Russian;
    if (layout == TypingLayout::Russian) return TypingLayout::English;
    return TypingLayout::Unknown;
}

wchar_t layoutLetter(wchar_t ch, TypingLayout source) {
    const bool englishSource = source == TypingLayout::English;
    if (source == TypingLayout::Unknown) return 0;
    if (const auto at = (englishSource ? english : russian).find(ch); at != english.npos)
        return (englishSource ? russian : english)[at];
    if (const auto at = (englishSource ? shifted : upperRussian).find(ch); at != english.npos)
        return (englishSource ? upperRussian : shifted)[at];
    return 0;
}

LayoutGuess judgeLayout(std::wstring_view typed, TypingLayout source, LayoutWord& result) {
    result.clear();
    if (typed.empty() || typed.size() > result.data.size() || source == TypingLayout::Unknown) return LayoutGuess::No;
    auto length = typed.size();
    if (!layoutLetter(typed.back(), source) && std::wstring_view(L"!?,.;").find(typed.back()) != typed.npos) --length;
    if (!length) return LayoutGuess::No;
    LayoutWord before, after;
    std::size_t capital = 0, letters = 0;
    bool leadingCapital = false;
    for (const wchar_t ch : typed.substr(0, length)) {
        const auto mapped = layoutLetter(ch, source);
        if (!mapped) return LayoutGuess::No;
        before.data[before.size++] = lower(ch);
        after.data[after.size++] = lower(mapped);
        if (!letter(ch, source)) continue;
        if (ch != lower(ch)) {
            leadingCapital |= !letters;
            ++capital;
        }
        ++letters;
    }
    if (codeShape(before.view()) || (capital && !(capital == 1 && leadingCapital) && capital != letters) ||
        (capital && capital == letters && letters > 1 && letters < 5)) return LayoutGuess::No;

    const auto check = [&](std::size_t size, bool unknown) {
        return judge(before.view().substr(0, size), after.view().substr(0, size), source, unknown);
    };
    auto guess = check(length, false);
    const bool ending = length == typed.size() && source == TypingLayout::English && length > 1 &&
        std::wstring_view(L",.;").find(typed.back()) != typed.npos;
    if (ending && guess != LayoutGuess::Yes) {
        if (const auto stem = check(length - 1, false); stem > guess) {
            guess = stem;
            --length;
        }
    }
    if (guess == LayoutGuess::No) {
        if (ending && typed.back() != L';') --length;
        guess = check(length, true);
    }
    if (guess == LayoutGuess::No) return guess;
    const bool capitals = capital && capital == letters && letters > 1;
    for (std::size_t i = 0; i < length; ++i) {
        const auto mapped = layoutLetter(typed[i], source);
        const auto position = capitals ? russian.find(mapped) : russian.npos;
        result.data[i] = position == russian.npos ? mapped : upperRussian[position];
    }
    if (length < typed.size()) result.data[length] = typed[length];
    result.size = typed.size();
    result.converted = length;
    return guess;
}

bool guessLayout(std::wstring_view typed, TypingLayout source, LayoutWord& result) {
    if (judgeLayout(typed, source, result) == LayoutGuess::Yes) return true;
    result.clear();
    return false;
}

}
