#include "search.h"

#include <algorithm>
#include <cwctype>
#include <limits>
#include <tuple>

namespace mt {
namespace {

constexpr int byKeyword = 2, byLayout = 3, fuzzy = 4, unmatched = 5;

std::wstring switchLayout(std::wstring_view text, bool toRussian) {
    constexpr std::wstring_view english = L"`qwertyuiop[]asdfghjkl;'zxcvbnm,./";
    constexpr std::wstring_view russian = L"ёйцукенгшщзхъфывапролджэячсмитьбю.";
    const auto source = toRussian ? english : russian;
    const auto target = toRussian ? russian : english;
    std::wstring result(text);
    for (auto& c : result) {
        const auto i = source.find(c);
        if (i != std::wstring_view::npos) c = target[i];
    }
    return result;
}

bool wordChar(wchar_t value) {
    WORD type = 0;
    GetStringTypeW(CT_CTYPE1, &value, 1, &type);
    return (type & (C1_ALPHA | C1_DIGIT)) != 0;
}

std::vector<unsigned> positions(std::size_t first, std::size_t count) {
    std::vector<unsigned> result;
    for (std::size_t i = first; i < first + count; ++i) result.push_back(static_cast<unsigned>(i));
    return result;
}

std::pair<int, std::vector<unsigned>> score(std::wstring_view text, std::wstring_view query) {
    if (text.starts_with(query)) return {0, positions(0, query.size())};
    for (auto i = text.find(query); i != std::wstring_view::npos; i = text.find(query, i + 1)) {
        if (i > 0 && !wordChar(text[i - 1])) return {1, positions(i, query.size())};
    }
    if (const auto i = text.find(query); i != std::wstring_view::npos) return {fuzzy, positions(i, query.size())};
    std::vector<unsigned> matched;
    std::size_t cursor = 0;
    for (wchar_t c : query) {
        const auto i = text.find(c, cursor);
        if (i == std::wstring_view::npos) return {unmatched, {}};
        matched.push_back(static_cast<unsigned>(i));
        cursor = i + 1;
    }
    return {fuzzy, std::move(matched)};
}

}

std::wstring lowerText(std::wstring_view text) {
    if (text.empty() || text.size() > static_cast<std::size_t>(std::numeric_limits<int>::max())) return {};
    std::wstring result(text);
    const int size = static_cast<int>(text.size());
    LCMapStringEx(LOCALE_NAME_INVARIANT, LCMAP_LOWERCASE, text.data(), size, result.data(), size,
        nullptr, nullptr, 0);
    return result;
}

std::vector<SearchMatch> searchActions(std::wstring_view query, const std::vector<SearchEntry>& entries) {
    const auto first = query.find_first_not_of(L" \t\r\n");
    if (first == std::wstring_view::npos) return {};
    query = query.substr(first, query.find_last_not_of(L" \t\r\n") - first + 1);
    const auto folded = lowerText(query);
    const auto russian = switchLayout(folded, true);
    const auto english = switchLayout(folded, false);
    std::vector<SearchMatch> result;
    for (std::size_t i = 0; i < entries.size(); ++i) {
        const auto& entry = entries[i];
        SearchMatch match{i, unmatched, {}};
        const auto evaluate = [&](std::wstring_view candidate, bool display) {
            const auto lowered = lowerText(candidate);
            auto [rank, indices] = score(lowered, folded);
            for (const auto* converted : {&russian, &english}) {
                if (rank <= byLayout || *converted == folded) continue;
                auto [other, marks] = score(lowered, *converted);
                other = other < byKeyword ? byLayout : other;
                if (other >= rank) continue;
                rank = other;
                indices = std::move(marks);
            }
            if (!display && rank >= fuzzy) return;
            if (!display) rank = std::max(rank, byKeyword);
            if (rank < match.rank) {
                match.rank = rank;
                match.emphasis = display ? std::move(indices) : std::vector<unsigned>{};
            }
        };
        evaluate(entry.title, true);
        evaluate(entry.alternate, false);
        for (const auto& keyword : entry.keywords) evaluate(keyword, false);
        if (match.rank < unmatched) result.push_back(std::move(match));
    }
    std::stable_sort(result.begin(), result.end(), [&](const auto& a, const auto& b) {
        return std::tuple(a.rank, -entries[a.index].recent) < std::tuple(b.rank, -entries[b.index].recent);
    });
    return result;
}

}

