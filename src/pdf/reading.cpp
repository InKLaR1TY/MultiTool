#include "pdfium.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace mt::pdf {
namespace {

using namespace detail;

struct TextGrid {
    int width;
    int height;
    static constexpr double units = 64;
};

bool separator(unsigned point) {
    return point <= 0x20 || (point >= 0x7f && point <= 0xa0) || point == 0x1680 ||
        (point >= 0x2000 && point <= 0x200b) || point == 0x2028 || point == 0x2029 ||
        point == 0x202f || point == 0x205f || point == 0x3000;
}

ocr::Box charBox(const Pdfium& api, void* page, void* text, int index, TextGrid grid) {
    double left = 0, right = 0, bottom = 0, top = 0;
    if (!api.FPDFText_GetCharBox(text, index, &left, &right, &bottom, &top) ||
        !std::isfinite(left) || !std::isfinite(right) || !std::isfinite(bottom) || !std::isfinite(top) ||
        std::max({std::abs(left), std::abs(right), std::abs(bottom), std::abs(top)}) > 1'000'000) return {};
    int x1 = 0, y1 = 0, x2 = 0, y2 = 0;
    if (!api.FPDF_PageToDevice(page, 0, 0, grid.width, grid.height, 0, left, top, &x1, &y1) ||
        !api.FPDF_PageToDevice(page, 0, 0, grid.width, grid.height, 0, right, bottom, &x2, &y2)) return {};
    const int x = std::clamp(std::min(x1, x2), 0, grid.width);
    const int y = std::clamp(std::min(y1, y2), 0, grid.height);
    const int endX = std::clamp(std::max(x1, x2), 0, grid.width);
    const int endY = std::clamp(std::max(y1, y2), 0, grid.height);
    return {x / grid.units, y / grid.units, (endX - x) / grid.units, (endY - y) / grid.units};
}

bool sameWord(const ocr::Box& previous, const ocr::Box& next) {
    const auto overlap = std::min(previous.y + previous.height, next.y + next.height) - std::max(previous.y, next.y);
    const auto height = std::max(previous.height, next.height);
    return overlap >= 0.25 * std::min(previous.height, next.height) &&
        next.x >= previous.x - 0.35 * height && next.x - previous.x - previous.width <= 0.6 * height;
}

ocr::Box unite(const ocr::Box& first, const ocr::Box& second) {
    const auto x = std::min(first.x, second.x);
    const auto y = std::min(first.y, second.y);
    return {x, y, std::max(first.x + first.width, second.x + second.width) - x,
        std::max(first.y + first.height, second.y + second.height) - y};
}

std::vector<ocr::Word> pageWords(const Pdfium& api, void* page, const Control& control) {
    const auto size = pageSize(api, page);
    const TextGrid grid{static_cast<int>(std::ceil(size.width * TextGrid::units)),
        static_cast<int>(std::ceil(size.height * TextGrid::units))};
    const PdfHandle text(api.FPDFText_LoadPage(page), api.FPDFText_ClosePage);
    require(static_cast<bool>(text), "error.pdf.text");
    const int count = api.FPDFText_CountChars(text.get());
    require(count >= 0 && count <= 1'000'000, "error.pdf.limit");
    std::vector<ocr::Word> words;
    ocr::Word word;
    ocr::Box previous;
    auto finish = [&] {
        if (word.text.empty()) return;
        require(words.size() < 100'000, "error.pdf.limit");
        words.push_back(std::exchange(word, {}));
    };

    for (int index = 0; index < count; ++index) {
        if (index % 256 == 0) check(control);
        const unsigned point = api.FPDFText_IsHyphen(text.get(), index) == 1 ? '-' : api.FPDFText_GetUnicode(text.get(), index);
        if (separator(point)) {
            finish();
            continue;
        }
        const auto box = charBox(api, page, text.get(), index, grid);
        if (box.width <= 0 || box.height <= 0) {
            if (!word.text.empty() && point >= 0x300 && point <= 0x36f && word.text.size() <= 1020)
                appendCodePoint(word.text, point);
            continue;
        }
        if (!word.text.empty() && (!sameWord(previous, box) || word.text.size() > 1020)) finish();
        word.box = word.text.empty() ? box : unite(word.box, box);
        appendCodePoint(word.text, point);
        previous = box;
    }
    finish();
    return words;
}

}

Result<std::string> extractText(const Engines& engines, const Source& source, std::span<const Range> ranges,
    const Control& control) noexcept {
    return guarded<std::string>(control, [&](auto& result) {
        Pdfium api(engines.pdfium, control);
        const Document doc(api, source, control);
        const auto pages = selectPages(doc.count(), ranges);
        for (std::size_t index = 0; index < pages.size(); ++index) {
            report(control, "notice.pdf.extracting", index, pages.size());
            const auto page = loadPage(api, doc.get(), pages[index]);
            const auto words = pageWords(api, page.get(), control);
            const auto layout = ocr::layout(words, {control.stop, control.deadline});
            check(control);
            require(layout.errorKey.empty(), layout.errorKey == "error.ocr.memory" ? "error.pdf.memory" :
                layout.errorKey == "error.ocr.result_limit" ? "error.pdf.limit" : "error.pdf.text");
            if (layout.text.empty()) continue;
            if (!result.value.empty()) result.value += "\n\n";
            require(layout.text.size() <= (64u << 20) - result.value.size(), "error.pdf.limit");
            result.value += layout.text;
        }
        if (result.value.empty()) result.notices.push_back("notice.pdf.no_text");
        report(control, "notice.pdf.extracting", pages.size(), pages.size());
    });
}

}

