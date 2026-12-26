#include "detail.h"

#include <algorithm>
#include <new>

namespace mt::ocr {
namespace {

using namespace detail;
using WordRange = std::span<Word>;

double centerY(const Word& word) { return word.box.y + word.box.height / 2; }

bool byRow(const Word& first, const Word& second) {
    if (centerY(first) != centerY(second)) return centerY(first) < centerY(second);
    return first.box.x < second.box.x;
}

bool byLeft(const Word& first, const Word& second) {
    if (first.box.x != second.box.x) return first.box.x < second.box.x;
    return byRow(first, second);
}

double typicalHeight(WordRange words) {
    std::vector<double> heights;
    heights.reserve(words.size());
    for (const auto& word : words) heights.push_back(word.box.height);
    const auto middle = heights.begin() + static_cast<std::ptrdiff_t>(heights.size() / 2);
    std::nth_element(heights.begin(), middle, heights.end());
    return *middle;
}

struct VerticalExtent {
    double top;
    double bottom;
};

VerticalExtent extend(VerticalExtent extent, const Box& box) {
    return {std::min(extent.top, box.y), std::max(extent.bottom, bottom(box))};
}

std::size_t columnCut(WordRange words, double height, const Control& control) {
    if (words.size() < 4) return 0;
    std::sort(words.begin(), words.end(), byLeft);
    std::vector<VerticalExtent> suffix(words.size());
    VerticalExtent extent{words.back().box.y, bottom(words.back().box)};
    for (std::size_t i = words.size(); i > 0; --i) {
        if (i % 256 == 0) check(control);
        extent = extend(extent, words[i - 1].box);
        suffix[i - 1] = extent;
    }
    std::size_t cut = 0;
    double widest = 1.65 * height;
    double edge = right(words.front().box);
    extent = {words.front().box.y, bottom(words.front().box)};
    for (std::size_t i = 1; i + 1 < words.size(); ++i) {
        if (i % 256 == 0) check(control);
        const auto& box = words[i].box;
        const auto& next = suffix[i];
        const double overlap = std::min(extent.bottom, next.bottom) - std::max(extent.top, next.top);
        const double gap = box.x - edge;
        if (i >= 2 && gap >= widest && overlap >= 1.4 * height) {
            cut = i;
            widest = gap;
        }
        edge = std::max(edge, right(box));
        extent = extend(extent, box);
    }
    return cut;
}

std::size_t sectionCut(WordRange words, double height, const Control& control) {
    std::sort(words.begin(), words.end(), [](const Word& first, const Word& second) {
        return first.box.y < second.box.y;
    });
    std::size_t cut = 0;
    double widest = 1.2 * height;
    double edge = bottom(words.front().box);
    for (std::size_t i = 1; i < words.size(); ++i) {
        if (i % 256 == 0) check(control);
        const auto& box = words[i].box;
        const double gap = box.y - edge;
        if (gap >= widest) {
            cut = i;
            widest = gap;
        }
        edge = std::max(edge, bottom(box));
    }
    return cut;
}

void addLine(Result& result, WordRange row, double height, std::size_t firstParagraph) {
    std::sort(row.begin(), row.end(), byLeft);
    Line line{row.front().box, result.words.size(), row.size()};
    for (auto& word : row) {
        line.box = unite(line.box, word.box);
        result.words.push_back(std::move(word));
    }
    const bool first = firstParagraph == result.paragraphs.size();
    if (first || line.box.y - bottom(result.lines.back().box) > 0.7 * height ||
        line.box.x - result.lines.back().box.x > 0.85 * height) {
        result.paragraphs.push_back({line.box, result.lines.size(), 1});
    } else {
        auto& paragraph = result.paragraphs.back();
        paragraph.box = unite(paragraph.box, line.box);
        ++paragraph.lineCount;
    }
    result.lines.push_back(line);
}

void addColumn(Result& result, WordRange words, double height, const Control& control) {
    std::sort(words.begin(), words.end(), byRow);
    const auto firstParagraph = result.paragraphs.size();
    for (std::size_t start = 0; start < words.size();) {
        check(control);
        std::size_t end = start + 1;
        const auto& anchor = words[start];
        const double center = centerY(anchor);
        while (end < words.size()) {
            const double tolerance = 0.55 * std::min(anchor.box.height, words[end].box.height);
            if (centerY(words[end]) - center > tolerance) break;
            if (end % 256 == 0) check(control);
            ++end;
        }
        addLine(result, words.subspan(start, end - start), height, firstParagraph);
        start = end;
    }
    Box box = result.paragraphs[firstParagraph].box;
    for (std::size_t i = firstParagraph + 1; i < result.paragraphs.size(); ++i)
        box = unite(box, result.paragraphs[i].box);
    result.columns.push_back({box, firstParagraph, result.paragraphs.size() - firstParagraph});
}

void split(Result& result, WordRange words, double height, const Control& control, unsigned depth) {
    check(control);
    std::size_t cut = 0;
    bool horizontal = false;
    if (depth < 8) {
        cut = columnCut(words, height, control);
        if (!cut) {
            cut = sectionCut(words, height, control);
            horizontal = cut != 0;
        }
    }
    if (cut) {
        const auto firstColumn = result.columns.size();
        split(result, words.first(cut), height, control, depth + 1);
        split(result, words.subspan(cut), height, control, depth + 1);
        if (horizontal && result.columns.size() == firstColumn + 2) {
            auto& first = result.columns[firstColumn];
            const auto& last = result.columns.back();
            first.box = unite(first.box, last.box);
            first.paragraphCount += last.paragraphCount;
            result.columns.pop_back();
        }
    } else {
        addColumn(result, words, height, control);
    }
}

char32_t popLast(std::string_view& text) {
    if (text.empty()) return 0;
    std::size_t start = text.size() - 1;
    while (start && (static_cast<unsigned char>(text[start]) & 0xc0) == 0x80) --start;
    auto tail = text.substr(start);
    text.remove_suffix(text.size() - start);
    return nextCodePoint(tail);
}

std::size_t joinHyphen(std::string_view previous, std::string_view next) {
    const auto size = previous.size();
    const auto mark = popLast(previous);
    if (mark != U'-' && mark != U'‐' && mark != U'\u00ad') return 0;
    const auto bytes = size - previous.size();
    const auto before = popLast(previous);
    const auto after = nextCodePoint(next);
    const bool latin = isLatin(before) && after >= U'a' && after <= U'z';
    const bool cyrillic = isCyrillic(before) && ((after >= U'а' && after <= U'я') || after == U'ё');
    return latin || cyrillic ? bytes : 0;
}

void writeText(Result& result, const Control& control) {
    for (const auto& paragraph : result.paragraphs) {
        check(control);
        if (!result.text.empty()) result.text += "\n\n";
        const Word* previous = nullptr;
        for (const auto& line : std::span(result.lines).subspan(paragraph.firstLine, paragraph.lineCount)) {
            check(control);
            const auto words = std::span(result.words).subspan(line.firstWord, line.wordCount);
            if (previous) {
                const auto hyphen = joinHyphen(previous->text, words.front().text);
                if (hyphen) result.text.resize(result.text.size() - hyphen);
                else result.text += ' ';
            }
            for (std::size_t i = 0; i < words.size(); ++i) {
                if (i % 256 == 0) check(control);
                if (i) result.text += ' ';
                result.text += words[i].text;
            }
            previous = &words.back();
        }
    }
}

void validateWord(const Word& word) {
    const auto& box = word.box;
    if (!(box.x >= 0 && box.y >= 0 && box.width > 0 && box.height > 0 &&
        right(box) <= maxSide && bottom(box) <= maxSide) || word.text.empty())
        throw Issue{"error.ocr.invalid_word"};
    if (word.text.size() > maxWordBytes) throw Issue{"error.ocr.result_limit"};
    std::string_view remaining = word.text;
    while (!remaining.empty()) {
        const auto point = nextCodePoint(remaining);
        if (point <= 0x20 || (point >= 0x7f && point <= 0x9f) || point == 0x2028 || point == 0x2029)
            throw Issue{"error.ocr.invalid_word"};
    }
}

}

Result detail::arrange(std::vector<Word> words, const Control& control) {
    check(control);
    Result result;
    if (words.empty()) return result;
    result.words.reserve(words.size());
    split(result, words, typicalHeight(words), control, 0);
    writeText(result, control);
    check(control);
    return result;
}

Result layout(std::span<const Word> words, const Control& control) noexcept {
    try {
        check(control);
        if (words.size() > maxWords) throw Issue{"error.ocr.result_limit"};
        std::size_t bytes = 0;
        for (std::size_t i = 0; i < words.size(); ++i) {
            if (i % 256 == 0) check(control);
            validateWord(words[i]);
            bytes += words[i].text.size();
            if (bytes > maxTextBytes) throw Issue{"error.ocr.result_limit"};
        }
        return arrange({words.begin(), words.end()}, control);
    } catch (const Issue& issue) {
        return failure<Result>(issue.key);
    } catch (const std::bad_alloc&) {
        return failure<Result>("error.ocr.memory");
    } catch (...) {
        return failure<Result>("error.ocr.layout_failed");
    }
}

}
