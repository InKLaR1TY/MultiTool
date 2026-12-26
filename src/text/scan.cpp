#include "scan.h"

#include <algorithm>
#include <array>

namespace mt::text_detail {
namespace {

constexpr std::wstring_view latinDomains =
    L"com|net|org|ru|su|info|biz|io|dev|app|ai|me|tv|cc|co|edu|gov|mil|int|pro|mobi|online|site|website|space|"
    L"shop|store|xyz|club|tech|cloud|live|news|blog|wiki|digital|agency|studio|"
    L"ua|by|kz|uz|kg|am|ge|az|de|uk|fr|es|it|pl|eu|cz|ch|nl|se|fi|ee|lv|lt|cn|jp|kr|tr|ca|au|br|il|moscow";
constexpr std::wstring_view cyrillicDomains = L"рф|рус|бел|укр|қаз|срб|мкд|бг|ею|москва|дети|онлайн|сайт|орг|ком";
constexpr std::wstring_view extensions =
    L"txt|md|doc|docx|docm|rtf|odt|pdf|xls|xlsx|xlsm|csv|tsv|ods|ppt|pptx|odp|epub|fb2|djvu|jpg|jpeg|png|gif|bmp|webp|"
    L"svg|ico|tif|tiff|heic|raw|psd|ai|cdr|dwg|dxf|stl|step|stp|gcode|blend|mp3|wav|flac|ogg|m4a|aac|mp4|mkv|avi|mov|"
    L"webm|zip|rar|7z|tar|gz|iso|exe|msi|dll|sys|bat|cmd|ps1|sh|lnk|reg|ini|cfg|conf|log|json|xml|yml|yaml|toml|html|"
    L"htm|css|js|ts|jsx|tsx|vue|py|ipynb|cpp|hpp|java|kt|go|php|sql|db|sqlite|bak|tmp|torrent|apk|ttf|otf|woff|srt";

bool groupSpace(wchar_t ch) { return ch == L' ' || ch == 0xa0 || ch == 0x202f || ch == 0x2009; }
bool dash(wchar_t ch) { return ch == L'-' || (ch >= 0x2010 && ch <= 0x2014) || ch == 0x2212; }
bool invisible(wchar_t ch) { return (ch >= 0x200b && ch <= 0x200f) || ch == 0x2060 || ch == 0xfeff; }

std::size_t digitRun(std::wstring_view input, std::size_t start) {
    auto end = start;
    while (end < input.size() && digit(input[end])) ++end;
    return end - start;
}

bool digitAt(std::wstring_view input, std::size_t index) { return index < input.size() && digit(input[index]); }

std::size_t groupsEnd(std::wstring_view input, std::size_t first) {
    if (!first || first > 3 || first >= input.size() || input.front() == L'0') return first;
    const auto separator = input[first];
    const bool spaces = groupSpace(separator);
    if (!spaces && separator != L'.' && separator != L',') return first;
    auto end = first;
    std::size_t count = 0;
    while (end < input.size() && (spaces ? groupSpace(input[end]) : input[end] == separator) &&
           digitRun(input.substr(0, std::min(input.size(), end + 5)), end + 1) == 3) {
        end += 4;
        ++count;
    }
    if (spaces) return end;
    const bool punctuation = end < input.size() && (input[end] == L'.' || input[end] == L',') && digitAt(input, end + 1);
    if (punctuation && input[end] == separator) return first;
    return count > 1 || (count == 1 && punctuation) ? end : first;
}

bool startsWithFolded(std::wstring_view input, std::size_t start, std::wstring_view expected) {
    if (input.size() - start < expected.size()) return false;
    for (std::size_t index = 0; index < expected.size(); ++index) {
        if (lower(input[start + index]) != expected[index]) return false;
    }
    return true;
}

std::size_t schemeAt(std::wstring_view input, std::size_t start) {
    if (lower(input[start]) != L'h') return 0;
    return startsWithFolded(input, start, L"https://") ? 8 : startsWithFolded(input, start, L"http://") ? 7 : 0;
}

bool urlStop(wchar_t ch) {
    return ch <= L' ' || space(ch) || invisible(ch) || std::wstring_view(L"<>\"'«»“”„‘’…`\\").find(ch) != std::wstring_view::npos;
}

std::size_t urlEnd(std::wstring_view input, std::size_t position, std::size_t minimum) {
    std::size_t round = 0;
    std::size_t square = 0;
    std::size_t curly = 0;
    const auto closes = [](std::size_t& depth) { return depth && depth--; };
    for (; position < input.size() && !urlStop(input[position]); ++position) {
        const auto ch = input[position];
        if (ch == L'(') ++round;
        if (ch == L'[') ++square;
        if (ch == L'{') ++curly;
        if ((ch == L')' && !closes(round)) || (ch == L']' && !closes(square)) || (ch == L'}' && !closes(curly))) break;
        if ((ch == L',' || ch == L';') && position + 1 < input.size() && schemeAt(input, position + 1)) break;
    }
    while (position > minimum && std::wstring_view(L".,;:!?*|").find(input[position - 1]) != std::wstring_view::npos) --position;
    return position;
}

bool hostChar(wchar_t ch) { return word(ch) || ch == L'-' || ch == L'.' || ch == L'_'; }

std::size_t domainEnd(std::wstring_view host, bool known) {
    std::size_t accepted = 0;
    std::size_t start = 0;
    std::size_t labels = 0;
    bool latinAccepted = false;
    while (start < host.size()) {
        const auto end = std::min(host.find(L'.', start), host.size());
        const auto label = host.substr(start, end - start);
        if (label.empty() || label.front() == L'-') break;
        std::size_t letters = 0;
        while (letters < label.size() && letter(label[letters])) ++letters;
        const auto top = label.substr(0, letters);
        const bool puny = label.size() > 4 && startsWithFolded(label, 0, L"xn--");
        const bool latinTop = !top.empty() && std::ranges::all_of(top, latin);
        const bool uniform = latinTop || std::ranges::none_of(top, latin);
        const bool complete = letters == label.size() ||
            (label[letters] == L'-' && (letters + 1 == label.size() || (!latin(label[letters + 1]) && !digit(label[letters + 1])))) || (!known && digit(label[letters]));
        const auto folded = lowered(top.substr(0, 24));
        const bool consistent = folded == top || std::ranges::none_of(top, lowercase);
        const bool recognized = !known || (oneOf(latinDomains, folded) && consistent) ||
            (oneOf(cyrillicDomains, folded) && (folded.size() < 4 || folded == top));
        if (labels && (puny || (letters > 1 && uniform && complete && recognized && !(latinAccepted && !latinTop)))) {
            accepted = start + (puny ? label.size() : letters);
            latinAccepted = latinTop;
            if (accepted != end) return accepted;
        }
        if (label.back() == L'-') break;
        ++labels;
        start = end + 1;
    }
    return accepted;
}

struct DigitGroup {
    std::size_t start = 0;
    std::size_t end = 0;
    std::size_t next = 0;
    bool plus = false;
    bool open = false;
    bool close = false;
    bool spaced = true;
};

bool innChecksum(std::wstring_view value) {
    constexpr std::array<int, 9> weights{2, 4, 10, 3, 5, 9, 4, 6, 8};
    int sum = 0;
    for (std::size_t index = 0; index < weights.size(); ++index) sum += weights[index] * (value[index] - L'0');
    return sum % 11 % 10 == value[9] - L'0';
}

bool innRegion(std::wstring_view value) {
    return oneOf(L"90|93|94|95|97|99", value.substr(0, 2)) || oneOf(L"910|911|920", value.substr(0, 3));
}

bool requisiteBefore(std::wstring_view input, std::size_t start) {
    std::size_t skipped = 0;
    while (start && skipped < 4 && !letter(input[start - 1]) && !digit(input[start - 1])) {
        --start;
        ++skipped;
    }
    const auto end = start;
    while (start && end - start < 10 && letter(input[start - 1])) --start;
    return oneOf(L"инн|кпп|огрн|огрнип|бик|снилс|окпо|счет|счёт|inn|паспорт", lowered(input.substr(start, end - start)));
}

std::size_t internationalLength(std::wstring_view digits) {
    constexpr std::pair<std::wstring_view, std::size_t> countries[] = {
        {L"1", 11}, {L"7", 11}, {L"375", 12}, {L"380", 12}, {L"998", 12}, {L"996", 12}, {L"992", 12}, {L"993", 11},
        {L"994", 12}, {L"995", 12}, {L"374", 11}, {L"373", 11}, {L"972", 12}, {L"971", 12}, {L"44", 12}, {L"90", 12},
        {L"86", 13}, {L"33", 11}, {L"34", 11}, {L"48", 11}, {L"371", 11}, {L"370", 11}
    };
    for (const auto& [prefix, length] : countries) if (digits.starts_with(prefix)) return length;
    return 0;
}

std::size_t phoneGroups(std::wstring_view input, const std::vector<DigitGroup>& groups, std::size_t first) {
    const auto& head = groups[first];
    if (!head.plus && !head.spaced) return 0;
    std::wstring digits;
    std::array<std::size_t, 16> boundary{};
    for (auto index = first; index < groups.size(); ++index) {
        const auto& group = groups[index];
        if ((index != first && group.plus) || group.end - group.start + digits.size() > 15) break;
        if (index > first && index + 2 < groups.size() && group.spaced && !groups[index + 1].spaced && !groups[index + 2].spaced &&
            group.end - group.start <= 2 && groups[index + 1].end - groups[index + 1].start == 2 &&
            groups[index + 2].end - groups[index + 2].start == 4 && digits.size() >= 9) break;
        digits += input.substr(group.start, group.end - group.start);
        const bool attached = (index + 1 < groups.size() && !groups[index + 1].spaced && !groups[index + 1].plus) ||
            (index == first && !head.plus && group.end < input.size() && letter(input[group.end]));
        if (!attached) boundary[digits.size()] = index - first + 1;
    }
    if (digits.size() < 9) return 0;
    if (head.plus) {
        const auto length = internationalLength(digits);
        if (length && boundary[length]) return boundary[length];
        if (digits.front() == L'7' || digits.front() == L'1') return 0;
        for (std::size_t length2 = 15; length2 >= 9; --length2) if (boundary[length2]) return boundary[length2];
        return 0;
    }
    if (requisiteBefore(input, head.start)) return 0;
    const auto headSize = head.end - head.start;
    if ((digits.front() == L'7' || digits.front() == L'8') && boundary[11] &&
        std::wstring_view(L"34789").find(digits[1]) != std::wstring_view::npos &&
        (headSize == 1 || (headSize >= 4 && headSize <= 7) || headSize == 11)) return boundary[11];
    const auto count = boundary[10];
    if (!count) return 0;
    if (head.open && head.close && headSize >= 3 && headSize <= 5) return count;
    if (count == 1) return digits.front() == L'9' && !(innRegion(digits) && innChecksum(digits)) ? 1 : 0;
    if (headSize < 3 || headSize > 5) return 0;
    const auto groupSize = [&](std::size_t offset) { return groups[first + offset].end - groups[first + offset].start; };
    if (count == 3 && headSize == 3 && groupSize(1) == 3 && groupSize(2) == 4 && digits.front() >= L'2' &&
        !groups[first + 1].spaced && !groups[first + 2].spaced) return count;
    if (std::wstring_view(L"3489").find(digits.front()) == std::wstring_view::npos || (count == 2 && headSize == 4)) return 0;
    for (std::size_t offset = 1; offset < count; ++offset) if (groupSize(offset) < 2) return 0;
    return count;
}

Span phoneSpan(std::wstring_view input, const std::vector<DigitGroup>& groups, std::size_t first, std::size_t count) {
    auto start = groups[first].start;
    auto end = groups[first + count - 1].end;
    std::size_t depth = 0;
    bool balanced = true;
    for (auto index = first; index < first + count; ++index) {
        if (groups[index].open) ++depth;
        if (groups[index].close) {
            if (depth) --depth;
            else balanced = false;
        }
    }
    const auto& head = groups[first];
    if (count > 1 && head.open && head.close) --start;
    if (head.plus) while (input[start] != L'+') --start;
    if (count > 1 && balanced && groups[first + count - 1].close && !(head.open && !head.close)) ++end;
    return {start, end};
}

bool slash(wchar_t ch) { return ch == L'/' || ch == L'\\'; }

}

bool oneOf(std::wstring_view list, std::wstring_view value) {
    if (value.empty()) return false;
    for (auto position = list.find(value); position != list.npos; position = list.find(value, position + 1)) {
        const auto end = position + value.size();
        if ((!position || list[position - 1] == L'|') && (end == list.size() || list[end] == L'|')) return true;
    }
    return false;
}

NumberToken scanNumber(std::wstring_view input) {
    NumberToken result;
    const auto first = digitRun(input, 0);
    const auto whole = groupsEnd(input, first);
    for (const auto ch : input.substr(0, whole)) if (digit(ch)) result.value += static_cast<char>(ch);
    result.length = whole;
    const auto decimalAt = [&](std::size_t index) {
        return index < input.size() && (input[index] == L'.' || input[index] == L',') && digitAt(input, index + 1);
    };
    if (!decimalAt(whole)) return result;
    const auto fraction = digitRun(input, whole + 1);
    if (decimalAt(whole + 1 + fraction) && input[whole] == input[whole + 1 + fraction]) {
        result.chained = true;
        return result;
    }
    if (result.value.empty()) result.value = "0";
    result.value += '.';
    for (const auto ch : input.substr(whole + 1, fraction)) result.value += static_cast<char>(ch);
    result.length = whole + 1 + fraction;
    return result;
}

std::vector<Span> findNumbers(std::wstring_view input) {
    std::vector<Span> result;
    bool chain = false;
    for (std::size_t index = 0; index < input.size();) {
        const auto previous = index ? input[index - 1] : L' ';
        const bool leadingDot = input[index] == L'.' && digitAt(input, index + 1) && !word(previous) && previous != L'.';
        if (!digit(input[index]) && !leadingDot) {
            chain = false;
            ++index;
            continue;
        }
        auto end = index;
        if (chain) end += digitRun(input, index);
        else {
            const auto number = scanNumber(input.substr(index));
            chain = number.chained;
            end += std::max<std::size_t>(number.length, 1);
        }
        if (end < input.size() && (input[end] == L'e' || input[end] == L'E')) {
            const auto digits = end + 1 + (end + 1 < input.size() && (input[end + 1] == L'+' || input[end + 1] == L'-'));
            const auto length = digitRun(input, digits);
            if (length && length < 4 && (digits + length == input.size() || !word(input[digits + length]))) end = digits + length;
        }
        auto start = index;
        if (start && (input[start - 1] == L'+' || input[start - 1] == L'-' || input[start - 1] == L'−')) {
            const auto before = start > 1 ? input[start - 2] : L' ';
            if (!word(before) && before != L')' && before != L'%' && !dash(before) && before != L'.') --start;
        }
        if (input[index] != L'.' || end > index + 1) result.push_back({start, end});
        if (chain && end + 1 < input.size() && (input[end] == L'.' || input[end] == L',') && digit(input[end + 1])) ++end;
        else chain = false;
        index = end;
    }
    return result;
}

std::vector<Link> findUrls(std::wstring_view input) {
    std::vector<Link> result;
    for (std::size_t index = 0; index < input.size();) {
        if (!hostChar(input[index])) {
            ++index;
            continue;
        }
        const auto start = index;
        std::size_t scheme = 0;
        while (index < input.size() && hostChar(input[index]) && !(scheme = schemeAt(input, index))) ++index;
        if (scheme) {
            const auto host = index + scheme;
            if (host < input.size() && (word(input[host]) || input[host] == L'[')) {
                const auto end = urlEnd(input, host, host + 1);
                result.push_back({{index, end}, false});
                index = end;
            } else {
                index = host;
            }
            continue;
        }
        const auto previous = start ? input[start - 1] : L' ';
        const auto next = index < input.size() ? input[index] : L' ';
        if (next == L'@' || slash(previous) || previous == L'@') {
            if (previous == L'@' || slash(previous)) continue;
            ++index;
            while (index < input.size() && hostChar(input[index])) ++index;
            continue;
        }
        auto host = input.substr(start, index - start);
        std::size_t skipped = 0;
        while (skipped < host.size() && !letter(host[skipped]) && !digit(host[skipped])) ++skipped;
        host.remove_prefix(skipped);
        const bool web = startsWithFolded(host, 0, L"www.");
        const auto length = domainEnd(host, !web);
        const auto domain = lowered(host.substr(0, std::min<std::size_t>(length, 64)));
        const bool named = std::ranges::any_of(domain.substr(0, domain.rfind(L'.')), letter);
        if (!length || !named || oneOf(L"asp.net|ado.net|vb.net|ml.net", domain) ||
            (web && std::ranges::count(domain, L'.') < 2)) continue;
        auto end = start + skipped + length;
        bool bare = !web;
        if (end < input.size() && input[end] == L':' && digitAt(input, end + 1)) {
            end += 1 + digitRun(input, end + 1);
            bare = false;
        }
        if (end < input.size() && (input[end] == L'/' || input[end] == L'?' || input[end] == L'#')) {
            const auto full = urlEnd(input, end, end);
            if (full > end) bare = false;
            end = full;
        }
        result.push_back({{start + skipped, end}, bare});
        index = std::max(index, end);
    }
    return result;
}

std::vector<Span> findEmails(std::wstring_view input) {
    std::vector<Span> result;
    std::size_t floor = 0;
    for (auto at = input.find(L'@'); at != input.npos; at = input.find(L'@', at + 1)) {
        if (at < floor || at + 1 == input.size()) continue;
        auto hostEnd = at + 1;
        while (hostEnd < input.size() && hostEnd - at < 254 && hostChar(input[hostEnd])) ++hostEnd;
        const auto length = domainEnd(input.substr(at + 1, hostEnd - at - 1), false);
        if (!length) continue;
        const auto domain = input.substr(at + 1, length);
        if (domain.find(L'_') != domain.npos) continue;
        const bool international = std::ranges::any_of(domain, [](wchar_t ch) { return ch >= 0x80; });
        auto start = at;
        while (start > floor && at - start < 64) {
            const auto ch = input[start - 1];
            const bool plain = latin(ch) || digit(ch) || std::wstring_view(L"_+%.-&").find(ch) != std::wstring_view::npos;
            const bool apostrophe = ch == L'\'' && start < at && latin(input[start]) && start > floor + 1 && latin(input[start - 2]);
            if (!plain && !apostrophe && !(international && letter(ch))) break;
            --start;
        }
        while (start < at && std::wstring_view(L".-&%+").find(input[start]) != std::wstring_view::npos) ++start;
        if (start == at) continue;
        floor = at + 1 + length;
        result.push_back({start, floor});
    }
    return result;
}

std::vector<Span> findPhones(std::wstring_view input) {
    std::vector<Span> result;
    std::vector<DigitGroup> groups;
    for (std::size_t index = 0; index < input.size();) {
        const auto ch = input[index];
        if (!digit(ch) && ch != L'+' && ch != L'(') {
            ++index;
            continue;
        }
        if (digit(ch) && index && word(input[index - 1])) {
            index += digitRun(input, index);
            continue;
        }
        groups.clear();
        auto position = index;
        bool spaced = !index || (input[index - 1] != L'.' && !dash(input[index - 1])) ||
            (index > 1 && !digit(input[index - 2]));
        while (position < input.size()) {
            DigitGroup group;
            group.spaced = spaced;
            auto cursor = position;
            if (input[cursor] == L'+') {
                group.plus = true;
                ++cursor;
                if (cursor < input.size() && groupSpace(input[cursor])) ++cursor;
            }
            if (cursor < input.size() && input[cursor] == L'(') {
                group.open = true;
                ++cursor;
                if (cursor < input.size() && input[cursor] == L'+' && !group.plus) {
                    group.plus = true;
                    group.open = false;
                    ++cursor;
                }
            }
            const auto length = digitRun(input, cursor);
            if (!length) break;
            group.start = cursor;
            group.end = cursor += length;
            if (cursor < input.size() && input[cursor] == L')') {
                group.close = true;
                ++cursor;
            }
            position = cursor;
            std::size_t gap = 0;
            spaced = false;
            while (cursor < input.size() && gap < 3 && (groupSpace(input[cursor]) || dash(input[cursor]) || input[cursor] == L'.')) {
                spaced |= groupSpace(input[cursor]);
                ++cursor;
                ++gap;
            }
            group.next = cursor;
            groups.push_back(group);
            if (cursor >= input.size() || (!digit(input[cursor]) && input[cursor] != L'(' && input[cursor] != L'+')) break;
            position = cursor;
        }
        if (groups.empty()) {
            ++index;
            continue;
        }
        for (std::size_t first = 0; first < groups.size();) {
            const auto count = phoneGroups(input, groups, first);
            if (count) result.push_back(phoneSpan(input, groups, first, count));
            first += std::max<std::size_t>(count, 1);
        }
        index = std::max(index + 1, position);
    }
    return result;
}

std::vector<Link> findPaths(std::wstring_view input) {
    std::vector<Link> result;
    for (std::size_t index = 0; index < input.size();) {
        if (space(input[index])) {
            ++index;
            continue;
        }
        auto token = input.substr(index);
        while (index < input.size() && !space(input[index])) ++index;
        token.remove_suffix(input.size() - index);
        while (!token.empty() && std::wstring_view(L"\"'«“„([{<`").find(token.front()) != token.npos) token.remove_prefix(1);
        while (!token.empty() && std::wstring_view(L"\"'»”“)]}>`,;:!?.…").find(token.back()) != token.npos) token.remove_suffix(1);
        if (token.size() < 3 || std::ranges::none_of(token, letter)) continue;
        const auto start = static_cast<std::size_t>(token.data() - input.data());
        const auto dot = token.rfind(L'.');
        const bool file = dot != token.npos && dot && token.size() - dot < 9 && !slash(token[dot - 1]) &&
            oneOf(extensions, lowered(token.substr(dot + 1)));
        const auto slashes = std::ranges::count(token, L'/');
        const bool plain = std::ranges::all_of(token, [](wchar_t ch) {
            return latin(ch) || digit(ch) || std::wstring_view(L"_./-").find(ch) != std::wstring_view::npos;
        });
        const bool rooted = (latin(token[0]) && token[1] == L':' && slash(token[2])) || token.starts_with(L"~/") ||
            token.starts_with(L"./") || token.starts_with(L"../") || (token.front() == L'/' && slashes > 1 && word(token[1]));
        if (token.find(L'\\') != token.npos || rooted || (slashes && file) || (slashes > 1 && plain && !token.ends_with(L'/'))) {
            result.push_back({{start, start + token.size()}, false});
        } else if (file && std::ranges::all_of(token, [](wchar_t ch) {
            return word(ch) || std::wstring_view(L"_.-()+").find(ch) != std::wstring_view::npos;
        })) {
            result.push_back({{start, start + token.size()}, true});
        }
    }
    return result;
}

std::vector<Link> findReferences(std::wstring_view input) {
    auto all = findUrls(input);
    for (const auto& email : findEmails(input)) all.push_back({email, false});
    for (const auto& path : findPaths(input)) all.push_back(path);
    std::ranges::sort(all, [](const auto& left, const auto& right) {
        return left.start != right.start ? left.start < right.start : left.end > right.end;
    });
    std::vector<Link> result;
    for (const auto& link : all) {
        if (!result.empty() && link.start < result.back().end) {
            result.back().end = std::max(result.back().end, link.end);
            result.back().bare = result.back().bare && link.bare;
        } else {
            result.push_back(link);
        }
    }
    return result;
}

}
