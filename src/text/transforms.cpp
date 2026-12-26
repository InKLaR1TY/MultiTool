#include "scan.h"
#include "transforms.h"
#include "shared/strings.h"

#include <windows.h>

#include <algorithm>
#include <unordered_set>

namespace mt::text_detail {
namespace {

struct Lines {
    explicit Lines(std::wstring_view input) {
        while (!input.empty()) {
            const auto end = input.find_first_of(L"\r\n");
            values.push_back(input.substr(0, end));
            if (end == input.npos) break;
            const std::size_t width = input.substr(end).starts_with(L"\r\n") ? 2 : 1;
            if (first) {
                separator = width == 2 ? L"\r\n" : input.substr(end, 1);
                first = false;
            }
            input.remove_prefix(end + width);
            trailing = input.empty();
        }
    }

    std::vector<std::wstring_view> values;
    std::wstring_view separator = L"\n";
    bool trailing = false;

private:
    bool first = true;
};

bool lowSurrogate(wchar_t ch) { return ch >= 0xdc00 && ch <= 0xdfff; }

std::wstring collapse(std::wstring_view input) {
    std::wstring result;
    bool pending = false;
    for (const auto ch : input) {
        if (space(ch)) {
            pending = !result.empty();
            continue;
        }
        if (pending) result += L' ';
        pending = false;
        result += ch;
    }
    return result;
}

struct ExtraLetter {
    wchar_t letter;
    std::wstring_view gost;
    std::wstring_view web;
};

constexpr ExtraLetter extraLetters[] = {
    {L'і', L"ì", L"i"}, {L'ї', L"ï", L"yi"}, {L'є', L"ê", L"ye"}, {L'ґ', L"g̀", L"g"}, {L'ў', L"ŭ", L"u"},
    {L'ђ', L"đ", L"dj"}, {L'ј', L"ǰ", L"j"}, {L'љ', L"l̂", L"lj"}, {L'њ', L"n̂", L"nj"}, {L'ћ', L"ć", L"c"}, {L'џ', L"d̂", L"dz"},
    {L'ә', L"a̋", L"a"}, {L'ғ', L"ġ", L"g"}, {L'қ', L"ķ", L"k"}, {L'ң', L"ņ", L"n"}, {L'ө', L"ô", L"o"}, {L'ұ', L"u̇", L"u"},
    {L'ү', L"ù", L"u"}, {L'һ', L"ḥ", L"h"}
};

constexpr ExtraLetter foldedLetters[] = {
    {L'ß', {}, L"ss"}, {L'æ', {}, L"ae"}, {L'œ', {}, L"oe"}, {L'ø', {}, L"o"}, {L'ł', {}, L"l"}, {L'đ', {}, L"d"},
    {L'ð', {}, L"d"}, {L'þ', {}, L"th"}, {L'ı', {}, L"i"}, {L'ħ', {}, L"h"}, {L'ŋ', {}, L"n"}, {L'ə', {}, L"a"},
    {L'α', {}, L"a"}, {L'β', {}, L"v"}, {L'γ', {}, L"g"}, {L'δ', {}, L"d"}, {L'ε', {}, L"e"}, {L'ζ', {}, L"z"},
    {L'η', {}, L"i"}, {L'θ', {}, L"th"}, {L'ι', {}, L"i"}, {L'κ', {}, L"k"}, {L'λ', {}, L"l"}, {L'μ', {}, L"m"},
    {L'ν', {}, L"n"}, {L'ξ', {}, L"x"}, {L'ο', {}, L"o"}, {L'π', {}, L"p"}, {L'ρ', {}, L"r"}, {L'σ', {}, L"s"},
    {L'ς', {}, L"s"}, {L'τ', {}, L"t"}, {L'υ', {}, L"y"}, {L'φ', {}, L"f"}, {L'χ', {}, L"ch"}, {L'ψ', {}, L"ps"}, {L'ω', {}, L"o"}
};

std::wstring normalized(std::wstring_view input, NORM_FORM form) {
    if (input.empty() || std::ranges::all_of(input, [](wchar_t ch) { return ch < 0x80; }))
        return std::wstring(input);
    const auto size = static_cast<int>(input.size());
    std::wstring result(static_cast<std::size_t>(std::max(0, NormalizeString(form, input.data(), size, nullptr, 0))), L'\0');
    const auto length = NormalizeString(form, input.data(), size, result.data(), static_cast<int>(result.size()));
    if (length <= 0) return std::wstring(input);
    result.resize(static_cast<std::size_t>(length));
    return result;
}

enum class Hyphen { Drop, Keep };

Hyphen hyphenAtBreak(std::wstring_view line, std::wstring_view next) {
    auto end = line.size() - 1;
    auto start = end;
    while (start && letter(line[start - 1])) --start;
    const auto left = lowered(line.substr(start, end - start));
    end = 0;
    while (end < next.size() && letter(next[end])) ++end;
    const auto right = lowered(next.substr(0, end));
    if (uppercase(next.front()) || digit(next.front()) || left.empty()) return Hyphen::Keep;
    if (oneOf(L"кое|кой", left) || oneOf(L"либо|нибудь|таки", right)) return Hyphen::Keep;
    if (right == L"то") return left.ends_with(L'с') || oneOf(L"ле|золо|боло|реше|копы|коры|си|жи|пла|доло|ли", left) ? Hyphen::Drop : Hyphen::Keep;
    if (right == L"ка") {
        const bool verb = std::wstring_view(L"аеиуьяй").find(left.back()) != std::wstring_view::npos &&
            !left.ends_with(L"ей") && !left.ends_with(L"ой") && !oneOf(L"ча|чай|га|гай|ста|стай|зай|май|хозяй|редь", left);
        return verb ? Hyphen::Keep : Hyphen::Drop;
    }
    const auto ends = [&](std::initializer_list<std::wstring_view> tails) {
        return std::ranges::any_of(tails, [&](auto tail) { return right.ends_with(tail); });
    };
    if (left == L"по" && ends({L"ски", L"цки", L"ому", L"ему", L"ьи"})) return Hyphen::Keep;
    if (left == L"из" && oneOf(L"за|под", right)) return Hyphen::Keep;
    if (oneOf(L"в|во", left) && ends({L"ых", L"ьих"})) return Hyphen::Keep;
    if (oneOf(L"интернет|онлайн|бизнес|веб|вице|экс|пресс|мини|медиа|всё|все", left) && right.size() > 4) return Hyphen::Keep;
    return Hyphen::Drop;
}

bool shortPreposition(std::wstring_view value) {
    constexpr std::wstring_view prepositions[] = {
        L"а", L"в", L"и", L"к", L"о", L"с", L"у", L"я", L"за", L"из", L"на", L"не", L"от", L"по", L"до",
        L"А", L"В", L"И", L"К", L"О", L"С", L"У", L"Я", L"За", L"Из", L"На", L"Не", L"От", L"По", L"До"
    };
    return std::ranges::find(prepositions, value) != std::end(prepositions);
}

}

std::wstring identifier(std::wstring_view input, wchar_t separator) {
    std::wstring result;
    bool boundary = true;
    for (std::size_t index = 0; index < input.size(); ++index) {
        const auto ch = input[index];
        const bool emojiPart = surrogate(ch) || ch == 0xfe0f || ch == 0x200d || ch == 0x20e3;
        if (!word(ch) && !emojiPart) {
            boundary = true;
            continue;
        }
        const auto previous = index ? input[index - 1] : L' ';
        const auto next = index + 1 < input.size() ? input[index + 1] : L' ';
        const bool caseBoundary = uppercase(ch) && ((word(previous) && !uppercase(previous)) || (uppercase(previous) && lowercase(next)));
        if (!result.empty() && (boundary || caseBoundary)) {
            if (separator) result += separator;
            result += separator ? lower(ch) : upper(ch);
        } else {
            result += lower(ch);
        }
        boundary = false;
    }
    return result;
}

std::wstring transliterate(std::wstring_view source, bool links) {
    const auto input = normalized(source, NormalizationC);
    constexpr std::wstring_view letters = L"абвгдеёжзийклмнопрстуфхцчшщъыьэюя";
    constexpr std::wstring_view gost[] = {
        L"a", L"b", L"v", L"g", L"d", L"e", L"ë", L"ž", L"z", L"i", L"j", L"k", L"l",
        L"m", L"n", L"o", L"p", L"r", L"s", L"t", L"u", L"f", L"h", L"c", L"č", L"š", L"ŝ", L"ʺ",
        L"y", L"ʹ", L"è", L"û", L"â"
    };
    constexpr std::wstring_view gostUpper = L"ABVGDEËŽZIJKLMNOPRSTUFHCČŠŜʺYʹÈÛÂ";
    constexpr std::wstring_view web[] = {
        L"a", L"b", L"v", L"g", L"d", L"e", L"yo", L"zh", L"z", L"i", L"y", L"k", L"l",
        L"m", L"n", L"o", L"p", L"r", L"s", L"t", L"u", L"f", L"kh", L"ts", L"ch", L"sh", L"shch",
        L"", L"y", L"", L"e", L"yu", L"ya"
    };
    static_assert(std::size(gost) == letters.size() && std::size(web) == letters.size() && gostUpper.size() == letters.size());
    std::wstring result;
    for (std::size_t index = 0; index < input.size(); ++index) {
        const auto ch = input[index];
        const auto letter = letters.find(lower(ch));
        if (letter == letters.npos) {
            const auto extra = std::ranges::find(extraLetters, lower(ch), &ExtraLetter::letter);
            if (extra == std::end(extraLetters) || (!links && !extra->gost.size())) {
                result += ch;
                continue;
            }
            auto text = std::wstring(links ? extra->web : extra->gost);
            const bool capitals = uppercase(ch) && ((index && uppercase(input[index - 1])) ||
                (index + 1 < input.size() && uppercase(input[index + 1])));
            if (uppercase(ch) && !text.empty()) text.front() = upper(text.front());
            if (capitals) for (auto& part : text) part = upper(part);
            result += text;
        }
        else if (ch == lower(ch)) result += links ? web[letter] : gost[letter];
        else if (!links) result += gostUpper[letter];
        else if (!web[letter].empty()) {
            const bool allCaps = (index && russian(input[index - 1]) && lower(input[index - 1]) != input[index - 1]) ||
                (index + 1 < input.size() && russian(input[index + 1]) && lower(input[index + 1]) != input[index + 1]);
            for (std::size_t part = 0; part < web[letter].size(); ++part) {
                result += !part || allCaps ? upper(web[letter][part]) : web[letter][part];
            }
        }
    }
    return result;
}

std::wstring slug(std::wstring_view input) {
    std::wstring result;
    bool separator = false;
    const auto text = normalized(transliterate(input, true), NormalizationKD);
    for (std::size_t index = 0; index < text.size(); ++index) {
        const auto ch = lower(text[index]);
        if (mark(ch)) continue;
        const bool joined = (ch == L'\'' || ch == L'’' || ch == L'ʼ') && index && letter(text[index - 1]) &&
            index + 1 < text.size() && letter(text[index + 1]);
        if (joined) continue;
        const auto folded = std::ranges::find(foldedLetters, ch, &ExtraLetter::letter);
        if (!latin(ch) && !digit(ch) && folded == std::end(foldedLetters)) {
            separator = !result.empty();
            continue;
        }
        if (separator) result += L'-';
        if (folded != std::end(foldedLetters)) result += folded->web;
        else result += ch;
        separator = false;
    }
    return result;
}

std::wstring cleanSpaces(std::wstring_view input) {
    const Lines lines(input);
    std::wstring result;
    std::size_t pending = 0;
    for (const auto line : lines.values) {
        const auto cleaned = collapse(line);
        if (cleaned.empty()) {
            if (!result.empty()) pending = 2;
        } else {
            for (std::size_t index = 0; index < pending; ++index) result += lines.separator;
            result += cleaned;
            pending = 1;
        }
    }
    return result;
}

std::wstring joinLines(std::wstring_view input) {
    const Lines lines(input);
    std::wstring result;
    bool paragraphBreak = false;
    for (const auto line : lines.values) {
        const auto cleaned = collapse(line);
        if (cleaned.empty()) {
            paragraphBreak = !result.empty();
            continue;
        }
        if (paragraphBreak) {
            result += lines.separator;
            result += lines.separator;
        } else if (!result.empty()) {
            const bool hyphenated = result.size() > 1 && (result.back() == L'-' || result.back() == 0x2010) &&
                word(result[result.size() - 2]) && word(cleaned.front());
            if (result.back() == L'\u00ad') result.pop_back();
            else if (!hyphenated) result += L' ';
            else if (hyphenAtBreak(std::wstring_view(result).substr(result.size() - std::min<std::size_t>(result.size(), 32)), cleaned) == Hyphen::Drop) {
                result.pop_back();
            }
        }
        result += cleaned;
        paragraphBreak = false;
    }
    return result;
}

std::wstring typography(std::wstring_view input) {
    std::wstring result;
    std::size_t depth = 0;
    const auto find = [&](std::wstring_view set, wchar_t ch) { return set.find(ch) != set.npos; };
    const auto between = [&](std::size_t index, std::size_t width) {
        auto left = index;
        while (left && index - left < 16 && (space(input[left - 1]) || find(L"%‰°₽$€£)", input[left - 1]))) --left;
        auto right = index + width;
        while (right < input.size() && right - index < 16 && (space(input[right]) || find(L"$€£(+−", input[right]))) ++right;
        return left && digit(input[left - 1]) && right < input.size() && digit(input[right]);
    };
    for (std::size_t index = 0; index < input.size(); ++index) {
        const auto ch = input[index];
        const auto previous = index ? input[index - 1] : L' ';
        const auto next = index + 1 < input.size() ? input[index + 1] : L' ';
        if (ch == L'<' && (latin(next) || next == L'/' || next == L'!')) {
            const auto end = input.find_first_of(L"<>", index + 1);
            if (end != input.npos && input[end] == L'>') {
                result += input.substr(index, end + 1 - index);
                index = end;
                continue;
            }
        }
        if (ch == L'\n' || ch == L'\r') depth = 0;
        if (find(L"«„", ch)) ++depth;
        if (find(L"»“", ch) && depth) --depth;
        if (ch == L'"') {
            const auto last = result.empty() ? L' ' : result.back();
            const bool before = space(last) || find(L"([{«„—–-/=>", last);
            const bool after = space(next) || find(L".,;:!?…)]}»“<\"", next);
            const bool opens = before && (!after || !depth) && !(space(last) && after && index + 1 == input.size());
            if (opens) {
                result += depth ? L'„' : L'«';
                ++depth;
            } else if ((!depth && (digit(previous) || !after)) || (depth == 1 && digit(previous) && next == L'"')) {
                result += ch;
            } else {
                result += depth > 1 ? L'“' : L'»';
                if (depth) --depth;
            }
        } else if (ch == L'-' && previous == L' ' && index &&
                   (input.substr(index).starts_with(L"- ") || input.substr(index).starts_with(L"-- ")) &&
                   !between(index, next == L'-' ? 2 : 1)) {
            const auto width = next == L'-' ? 2 : 1;
            result.back() = L'\u00a0';
            result += L'—';
            index += static_cast<std::size_t>(width) - 1;
        } else if (ch == L' ' && index + 1 < input.size() && word(next)) {
            auto start = index;
            while (start && index - start < 3 && word(input[start - 1])) --start;
            result += shortPreposition(input.substr(start, index - start)) ? L'\u00a0' : ch;
        } else {
            result += ch;
        }
    }
    return result;
}

std::wstring transformLines(std::wstring_view input, LineOperation operation) {
    Lines lines(input);
    if (operation == LineOperation::Sort) {
        std::ranges::stable_sort(lines.values, [](auto left, auto right) {
            return std::lexicographical_compare(left.begin(), left.end(), right.begin(), right.end(), [](auto a, auto b) {
                const auto order = [](auto ch) {
                    return ch == L'ё' || ch == L'Ё' ? 2 * L'е' + 1 : 2 * lower(ch);
                };
                return order(a) < order(b);
            });
        });
    }
    if (operation == LineOperation::Unique) {
        std::unordered_set<std::wstring_view> seen;
        std::erase_if(lines.values, [&](auto line) { return !seen.insert(line).second; });
    }
    if (operation == LineOperation::Reverse) std::ranges::reverse(lines.values);

    std::wstring result;
    for (std::size_t index = 0; index < lines.values.size(); ++index) {
        if (index) result += lines.separator;
        if (operation == LineOperation::Number) result += std::to_wstring(index + 1) + L". ";
        result += lines.values[index];
    }
    if (lines.trailing) result += lines.separator;
    return result;
}

ActionResult countText(std::wstring_view input) {
    const Lines lines(input);
    std::size_t characters = 0;
    std::size_t nonSpace = 0;
    std::size_t words = 0;
    bool inWord = false;
    for (std::size_t index = 0; index < input.size(); ++index) {
        const auto ch = input[index];
        if (!lowSurrogate(ch)) {
            ++characters;
            if (!space(ch)) ++nonSpace;
        }
        const bool joins = inWord && std::wstring_view(L"-'’\u2010\u2011\u00ad").find(ch) != std::wstring_view::npos &&
            index + 1 < input.size() && word(input[index + 1]);
        if (word(ch) && !inWord) ++words;
        inWord = word(ch) || joins;
    }
    std::size_t paragraphs = 0;
    bool inParagraph = false;
    for (const auto line : lines.values) {
        const bool nonEmpty = !trim(line).empty();
        if (nonEmpty && !inParagraph) ++paragraphs;
        inParagraph = nonEmpty;
    }
    return success(dumpJson(Json::Object{{"characters", characters}, {"nonSpace", nonSpace},
        {"words", words}, {"lines", lines.values.size()}, {"paragraphs", paragraphs}}));
}

ActionResult diffText(std::wstring_view input, std::wstring_view other) {
    if (input == other) return success({});
    Lines before(input);
    Lines after(other);
    if (before.trailing) before.values.emplace_back();
    if (after.trailing) after.values.emplace_back();
    const auto& left = before.values;
    const auto& right = after.values;
    const auto columns = right.size() + 1;
    constexpr std::size_t cellLimit = 2000000;
    if (left.size() + 1 > cellLimit / columns) return failure("error.text.diff_limit");

    std::vector<std::uint32_t> lengths((left.size() + 1) * columns);
    for (auto row = left.size(); row-- > 0;) {
        for (auto col = right.size(); col-- > 0;) {
            const auto pos = row * columns + col;
            lengths[pos] = left[row] == right[col] ? 1 + lengths[pos + columns + 1] :
                std::max(lengths[pos + columns], lengths[pos + 1]);
        }
    }

    std::wstring result;
    std::size_t row = 0;
    std::size_t col = 0;
    const auto add = [&](std::wstring_view prefix, std::wstring_view line) {
        if (!result.empty()) result += L"\r\n";
        result += prefix;
        result += line;
    };
    while (row < left.size() || col < right.size()) {
        if (row < left.size() && col < right.size() && left[row] == right[col]) {
            add(L"  ", left[row]);
            ++row;
            ++col;
        } else if (row < left.size() &&
                   (col == right.size() || lengths[(row + 1) * columns + col] >= lengths[row * columns + col + 1])) {
            add(L"- ", left[row++]);
        } else {
            add(L"+ ", right[col++]);
        }
    }
    return success(wideToUtf8(result).value_or(""));
}

}

