#include "scan.h"
#include "transforms.h"

#include <algorithm>

namespace mt::text_detail {
namespace {

constexpr std::wstring_view abbreviations =
    L"см|стр|рис|табл|гл|ул|пр|просп|пер|пл|им|руб|коп|тыс|млн|млрд|трлн|др|напр|ср|св|обл|гор|тел|доб|корп|кв|эт|"
    L"мин|сек|гг|вв|англ|рус|лат|нем|греч|фр|проч|прим|ред|изд|акад|проф|доц|ст|зам|зав|"
    L"vs|mr|mrs|ms|dr|prof|st|inc|ltd|jr|sr|approx|fig|vol|pp|etc|al|eg|ie";

enum class Start { No, Keep, Yes };

struct WordInfo {
    std::size_t start = 0;
    std::size_t end = 0;
    std::size_t letters = 0;
    std::size_t capitals = 0;
    std::size_t small = 0;
    bool digits = false;
    bool keep = false;
};

bool apostrophe(wchar_t ch) { return ch == L'\'' || ch == L'’' || ch == L'ʼ'; }

bool hyphen(wchar_t ch) { return ch == L'-' || ch == 0x2010 || ch == 0x2011; }

std::vector<WordInfo> wordsOf(std::wstring_view input, const std::vector<Link>& references) {
    std::vector<WordInfo> result;
    auto reference = references.begin();
    for (std::size_t index = 0; index < input.size();) {
        if (reference != references.end() && index >= reference->start) {
            index = reference++->end;
            continue;
        }
        if (!word(input[index])) {
            ++index;
            continue;
        }
        WordInfo info{index, index};
        const auto limit = reference == references.end() ? input.size() : reference->start;
        while (info.end < limit && (word(input[info.end]) ||
            (apostrophe(input[info.end]) && info.end + 1 < limit && letter(input[info.end - 1]) && letter(input[info.end + 1])))) {
            const auto ch = input[info.end++];
            info.letters += letter(ch);
            info.capitals += uppercase(ch);
            info.small += lowercase(ch);
            info.digits |= digit(ch);
        }
        index = info.end;
        result.push_back(info);
    }
    return result;
}

bool textInCapitals(std::wstring_view input, const std::vector<WordInfo>& words) {
    return std::ranges::none_of(words, [&](const auto& info) {
        return info.small && (info.small > info.capitals || (info.capitals == 1 && uppercase(input[info.start])));
    });
}

void markAbbreviations(std::wstring_view input, std::vector<WordInfo>& words) {
    const auto capital = [](const WordInfo& info) { return info.letters && info.capitals == info.letters; };
    for (std::size_t first = 0; first < words.size();) {
        if (!capital(words[first])) {
            ++first;
            continue;
        }
        auto last = first;
        std::size_t longWords = 0;
        std::size_t count = 0;
        while (last < words.size() && capital(words[last])) {
            longWords += words[last].letters > 5 &&
                !oneOf(L"юнеско|юнисеф|магатэ|unesco|unicef", lowered(input.substr(words[last].start, words[last].letters)));
            count += words[last].letters > 1;
            ++last;
        }
        for (; first < last; ++first) {
            words[first].keep = !longWords && count < 3 && (words[first].letters > 1 || words[first].digits);
        }
    }
}

bool titleAfterHyphen(std::wstring_view previous, std::wstring_view current) {
    if (oneOf(L"to|of|in|on|the|and|or|a|an|by|for|at|as|up", current)) return false;
    if (latin(current.front())) return true;
    return oneOf(L"нью|санкт|йошкар|улан|усть|лос|сан|алма|ростов|комсомольск|на", previous) &&
        !oneOf(L"на|то|либо|нибудь|де", current) && !(previous == L"на" && current != L"дону" && current != L"амуре");
}

Start afterTerminator(std::wstring_view input, std::size_t index, const WordInfo* previous) {
    auto next = index + 1;
    const bool closed = next < input.size() && std::wstring_view(L"\"'»”“)]").find(input[next]) != std::wstring_view::npos;
    while (next < input.size() && std::wstring_view(L"\"'»”“)]").find(input[next]) != std::wstring_view::npos) ++next;
    if (next < input.size() && !space(input[next])) return Start::No;
    if (closed) return Start::Keep;
    if (input[index] != L'.' || !previous || previous->end != index || previous->digits) return Start::Yes;
    const auto name = lowered(input.substr(previous->start, std::min<std::size_t>(previous->end - previous->start, 16)));
    const bool dotted = previous->start && input[previous->start - 1] == L'.';
    if (previous->letters == 1 && (dotted || std::wstring_view(L"яiо").find(name.front()) == std::wstring_view::npos)) return Start::Keep;
    return oneOf(abbreviations, name) ? Start::Keep : Start::Yes;
}

}

std::wstring changeCase(std::wstring_view input, LetterCase mode) {
    std::wstring result(input);
    if (mode == LetterCase::Upper || mode == LetterCase::Lower || mode == LetterCase::Invert) {
        for (auto& ch : result) {
            if (mode == LetterCase::Upper) ch = upper(ch);
            else if (mode == LetterCase::Lower) ch = lower(ch);
            else ch = uppercase(ch) ? lower(ch) : upper(ch);
        }
        return result;
    }

    const auto references = findReferences(input);
    auto words = wordsOf(input, references);
    const bool capitals = textInCapitals(input, words);
    if (!capitals) markAbbreviations(input, words);
    auto reference = references.begin();
    std::size_t scanned = 0;
    auto start = Start::Yes;
    const WordInfo* previous = nullptr;
    const auto advance = [&](std::size_t limit) {
        for (; scanned < limit; ++scanned) {
            if (reference != references.end() && scanned >= reference->start) {
                scanned = reference->end - 1;
                ++reference;
                start = Start::No;
                previous = nullptr;
                continue;
            }
            const auto ch = input[scanned];
            if (ch == L'\r' || ch == L'\n') start = Start::Yes;
            else if (ch == L'.' || ch == L'!' || ch == L'?' || ch == L'…') {
                const auto next = afterTerminator(input, scanned, previous);
                if (next != Start::No) start = next;
            }
        }
    };
    for (const auto& info : words) {
        advance(info.start);
        const auto first = input[info.start];
        const bool originalCapital = uppercase(first) && !capitals;
        bool capitalize = false;
        if (mode == LetterCase::Sentence) {
            capitalize = start == Start::Yes || (start == Start::Keep && originalCapital) ||
                ((first == L'I' || (first == L'i' && info.letters > 1 && info.end - info.start > 2 && apostrophe(input[info.start + 1]))) &&
                 (info.letters == 1 || apostrophe(input[info.start + 1])));
        } else {
            const auto before = info.start ? input[info.start - 1] : L' ';
            if (previous && hyphen(before) && previous->end + 1 == info.start) {
                capitalize = originalCapital || titleAfterHyphen(
                    lowered(input.substr(previous->start, std::min<std::size_t>(previous->end - previous->start, 16))),
                    lowered(input.substr(info.start, std::min<std::size_t>(info.end - info.start, 16))));
            } else {
                capitalize = originalCapital || !(before == L'.' && previous && previous->end + 1 == info.start);
            }
        }
        if (!info.keep) {
            for (auto index = info.start; index < info.end; ++index) result[index] = lower(result[index]);
            if (capitalize) result[info.start] = upper(result[info.start]);
            if (originalCapital && mode == LetterCase::Title && info.end - info.start > 2 && apostrophe(input[info.start + 1]) &&
                uppercase(input[info.start + 2])) result[info.start + 2] = input[info.start + 2];
        }
        start = Start::No;
        previous = &info;
        scanned = info.end;
    }
    return result;
}

}
