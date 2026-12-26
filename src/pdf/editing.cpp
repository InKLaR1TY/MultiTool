#include "pdfium.h"

#include "formats/io.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>

namespace mt::pdf {
namespace {

using namespace detail;

void import(const Pdfium& api, void* target, const Document& source, std::span<const int> indexes, int at,
    const Control& control) {
    check(control);
    require(api.FPDF_ImportPagesByIndex(target, source.get(), indexes.data(),
        static_cast<unsigned long>(indexes.size()), at), "error.pdf.edit");
    check(control);
}

void saveSelected(const Pdfium& api, const Document& source, std::span<const int> pages, const Path& path,
    const Control& control) {
    const auto target = newDocument(api);
    import(api, target.get(), source, pages, 0, control);
    save(api, target.get(), path, control);
}

std::vector<Range> splitRanges(const Pdfium& api, const Document& source, const SplitOptions& options,
    const Control& control) {
    std::vector<Range> ranges;
    switch (options.mode) {
    case SplitOptions::Mode::Ranges:
        require(!options.ranges.empty(), "error.pdf.range");
        require(options.ranges.size() <= maxPages, "error.pdf.limit");
        return {options.ranges.begin(), options.ranges.end()};
    case SplitOptions::Mode::Every:
        require(options.every >= 1 && options.every <= maxPages, "error.pdf.range");
        for (int first = 1; first <= source.count(); first += options.every)
            ranges.push_back({first, std::min(first + options.every - 1, source.count())});
        return ranges;
    case SplitOptions::Mode::Bookmarks:
        break;
    default:
        fail("error.pdf.range");
    }
    require(options.bookmarkDepth < 64, "error.pdf.range");
    const auto marks = readBookmarks(api, source, control);
    std::vector<bool> starts(static_cast<std::size_t>(source.count()) + 1);
    bool found = false;
    for (const auto& mark : marks) {
        if (mark.page && mark.depth == options.bookmarkDepth) {
            starts[static_cast<std::size_t>(mark.page)] = true;
            found = true;
        }
    }
    require(found, "error.pdf.no_bookmarks");
    int start = 1;
    for (int page = 2; page <= source.count(); ++page) {
        if (!starts[static_cast<std::size_t>(page)]) continue;
        ranges.push_back({start, page - 1});
        start = page;
    }
    ranges.push_back({start, source.count()});
    return ranges;
}

Path defaultFont() {
    wchar_t folder[MAX_PATH]{};
    const auto length = GetWindowsDirectoryW(folder, MAX_PATH);
    require(length > 0 && length < MAX_PATH, "error.pdf.font");
    return Path(folder) / L"Fonts" / L"arial.ttf";
}

PdfHandle loadFont(const Pdfium& api, void* doc, const Path& supplied, const Control& control) {
    check(control);
    const auto bytes = formats::readFileBytes(supplied.empty() ? defaultFont() : supplied, 32u << 20);
    check(control);
    require(bytes && !bytes->empty(), "error.pdf.font");
    PdfHandle font(api.FPDFText_LoadFont(doc, bytes->data(), static_cast<std::uint32_t>(bytes->size()), 2, 1),
        api.FPDFFont_Close);
    require(static_cast<bool>(font), "error.pdf.font");
    return font;
}

struct Point {
    double x;
    double y;
};

struct Canvas {
    PageSize size;
    Point origin;
    Point right;
    Point up;
};

Canvas canvas(const Pdfium& api, void* page) {
    const auto size = pageSize(api, page);
    constexpr int extent = 1024;
    Point origin{}, right{}, up{};
    require(api.FPDF_DeviceToPage(page, 0, 0, extent, extent, 0, 0, extent, &origin.x, &origin.y) &&
        api.FPDF_DeviceToPage(page, 0, 0, extent, extent, 0, extent, extent, &right.x, &right.y) &&
        api.FPDF_DeviceToPage(page, 0, 0, extent, extent, 0, 0, 0, &up.x, &up.y), "error.pdf.page");
    return {size, origin, {(right.x - origin.x) / size.width, (right.y - origin.y) / size.width},
        {(up.x - origin.x) / size.height, (up.y - origin.y) / size.height}};
}

struct Bounds {
    float left;
    float bottom;
    float right;
    float top;

    double width() const { return static_cast<double>(right) - left; }
    double height() const { return static_cast<double>(top) - bottom; }
};

Bounds bounds(const Pdfium& api, void* object) {
    Bounds box{};
    require(api.FPDFPageObj_GetBounds(object, &box.left, &box.bottom, &box.right, &box.top) &&
        box.width() > 0 && std::isfinite(box.width()) && box.height() > 0 && std::isfinite(box.height()), "error.pdf.text");
    return box;
}

PdfHandle textObject(const Pdfium& api, void* doc, void* font, double size, std::string_view text) {
    require(!text.empty() && text.size() <= 4096, "error.pdf.text");
    const auto units = wide(text);
    std::vector<unsigned short> content;
    content.reserve(units.size() + 1);
    for (const wchar_t ch : units) {
        require(ch >= 0x20 && !(ch >= 0xd800 && ch <= 0xdfff) && !(ch >= 0x7f && ch <= 0x9f) &&
            ch != 0x2028 && ch != 0x2029, "error.pdf.text");
        content.push_back(static_cast<unsigned short>(ch));
    }
    content.push_back(0);
    PdfHandle object(api.FPDFPageObj_CreateTextObj(doc, font, static_cast<float>(size)), api.FPDFPageObj_Destroy);
    require(object && api.FPDFText_SetText(object.get(), content.data()), "error.pdf.text");
    return object;
}

void place(const Pdfium& api, void* page, PdfHandle object, const Canvas& area, Bounds box, double x, double y,
    double scaleX = 1, double scaleY = 1) {
    x -= box.left * scaleX;
    y -= box.bottom * scaleY;
    api.FPDFPageObj_Transform(object.get(), area.right.x * scaleX, area.right.y * scaleX,
        area.up.x * scaleY, area.up.y * scaleY, area.origin.x + area.right.x * x + area.up.x * y,
        area.origin.y + area.right.y * x + area.up.y * y);
    api.FPDFPage_InsertObject(page, object.release());
}

void generate(const Pdfium& api, void* page) {
    require(api.FPDFPage_GenerateContent(page), "error.pdf.edit");
}

Files overlay(const Engines& engines, const Path& source, const Path& output, const Overlay& style,
    const Numbering* numbering, const Control& control) noexcept {
    return guarded<Paths>(control, [&](Files& result) {
        require(style.fontSize >= 1 && style.fontSize <= 512 && style.opacity <= 255 && style.rgb <= 0xffffff,
            "error.pdf.overlay");
        if (numbering) require(numbering->bottomMargin >= 0 && numbering->bottomMargin <= maxPoints, "error.pdf.overlay");
        Pdfium api(engines.pdfium, control);
        const Document doc(api, {source}, control);
        plain(api, doc.get());
        const auto selected = selectPages(doc.count(), style.pages);
        const auto font = loadFont(api, doc.get(), style.font, control);
        Outputs outputs(output.parent_path());
        const auto path = outputs.add(output.filename());
        for (std::size_t index = 0; index < selected.size(); ++index) {
            report(control, "notice.pdf.editing", index, selected.size());
            const auto page = loadPage(api, doc.get(), selected[index]);
            const auto area = canvas(api, page.get());
            std::string text(style.text);
            if (numbering) text += std::to_string(static_cast<std::int64_t>(numbering->firstNumber) + selected[index]);
            auto object = textObject(api, doc.get(), font.get(), style.fontSize, text);
            require(api.FPDFPageObj_SetFillColor(object.get(), (style.rgb >> 16) & 255, (style.rgb >> 8) & 255,
                style.rgb & 255, style.opacity), "error.pdf.overlay");
            const auto box = bounds(api, object.get());
            const double scale = style.span > 0 && box.width() > 0 && box.height() > 0 ?
                std::min(area.size.width * style.span / box.width(), area.size.height * style.span / box.height()) : 1;
            const double width = box.width() * scale, height = box.height() * scale;
            const double y = numbering ? numbering->bottomMargin : (area.size.height - height) / 2;
            require(width <= area.size.width && y >= 0 && y + height <= area.size.height, "error.pdf.overlay");
            place(api, page.get(), std::move(object), area, box, (area.size.width - width) / 2, y, scale, scale);
            generate(api, page.get());
        }
        save(api, doc.get(), path, control);
        report(control, "notice.pdf.editing", selected.size(), selected.size());
        result.value = outputs.commit(control);
    });
}

void insertOcrPage(const Pdfium& api, const Document& doc, void* font, const OcrPage& input, const Control& control) {
    const auto page = loadPage(api, doc.get(), input.page - 1);
    const auto area = canvas(api, page.get());
    require(input.imageWidth >= 1 && input.imageWidth <= maxSide && input.imageHeight >= 1 && input.imageHeight <= maxSide,
        "error.pdf.ocr");
    const double sx = area.size.width / input.imageWidth;
    const double sy = area.size.height / input.imageHeight;
    for (const auto& word : input.words) {
        check(control);
        const auto& box = word.box;
        if (!(box.x >= 0 && box.y >= 0 && box.width > 0 && box.height > 0 &&
            box.x + box.width <= input.imageWidth + 1 && box.y + box.height <= input.imageHeight + 1)) continue;
        PdfHandle object(nullptr, api.FPDFPageObj_Destroy);
        Bounds glyphs{};
        try {
            object = textObject(api, doc.get(), font, 12, word.text);
            glyphs = bounds(api, object.get());
        } catch (const Issue&) {
            continue;
        }
        require(api.FPDFTextObj_SetTextRenderMode(object.get(), 3), "error.pdf.ocr");
        place(api, page.get(), std::move(object), area, glyphs, box.x * sx,
            (input.imageHeight - box.y - box.height) * sy, box.width * sx / glyphs.width(), box.height * sy / glyphs.height());
    }
    if (!input.words.empty()) generate(api, page.get());
}

}

Files merge(const Engines& engines, std::span<const Path> sources, const Path& output, const Control& control) noexcept {
    return guarded<Paths>(control, [&](Files& result) {
        require(!sources.empty() && sources.size() <= maxPages, "error.pdf.limit");
        Pdfium api(engines.pdfium, control);
        const auto target = newDocument(api);
        Outputs outputs(output.parent_path());
        const auto path = outputs.add(output.filename());
        int count = 0;
        std::uint64_t total = 0;
        for (std::size_t index = 0; index < sources.size(); ++index) {
            report(control, "notice.pdf.editing", index, sources.size());
            const auto input = openInput(sources[index]);
            total += fileSize(input.get());
            require(total <= maxOutput, "error.pdf.limit");
            const Document doc(api, {sources[index]}, control);
            plain(api, doc.get());
            require(doc.count() <= maxPages - count, "error.pdf.limit");
            const auto pages = selectPages(doc.count(), {});
            import(api, target.get(), doc, pages, count, control);
            count += doc.count();
        }
        save(api, target.get(), path, control);
        result.notices.push_back("notice.pdf.page_structure");
        report(control, "notice.pdf.editing", sources.size(), sources.size());
        result.value = outputs.commit(control);
    });
}

Files split(const Engines& engines, const Path& source, const Path& outputDirectory, const SplitOptions& options,
    const Control& control) noexcept {
    return guarded<Paths>(control, [&](Files& result) {
        Pdfium api(engines.pdfium, control);
        const Document doc(api, {source}, control);
        plain(api, doc.get());
        const auto ranges = splitRanges(api, doc, options, control);
        int total = 0;
        for (const auto& range : ranges) {
            require(range.first >= 1 && range.first <= range.last && range.last <= doc.count(), "error.pdf.range");
            total += range.last - range.first + 1;
            require(total <= maxPages, "error.pdf.limit");
        }
        Outputs outputs(outputDirectory);
        for (std::size_t index = 0; index < ranges.size(); ++index) {
            report(control, "notice.pdf.editing", index, ranges.size());
            const auto& range = ranges[index];
            std::vector<int> pages(static_cast<std::size_t>(range.last - range.first + 1));
            std::iota(pages.begin(), pages.end(), range.first - 1);
            const auto path = outputs.add(numbered(L"part", static_cast<int>(index) + 1, L".pdf"));
            saveSelected(api, doc, pages, path, control);
            outputs.account(path);
        }
        result.notices.push_back("notice.pdf.page_structure");
        report(control, "notice.pdf.editing", ranges.size(), ranges.size());
        result.value = outputs.commit(control);
    });
}

Files organize(const Engines& engines, const Path& source, const Path& output, std::span<const PageEdit> pages,
    const Control& control) noexcept {
    return guarded<Paths>(control, [&](Files& result) {
        Pdfium api(engines.pdfium, control);
        const Document doc(api, {source}, control);
        plain(api, doc.get());
        require(!pages.empty() && pages.size() <= static_cast<std::size_t>(doc.count()), "error.pdf.range");
        const auto target = newDocument(api);
        std::vector<int> indexes;
        indexes.reserve(pages.size());
        std::vector<bool> seen(static_cast<std::size_t>(doc.count()));
        for (const auto& edit : pages) {
            require(edit.page >= 1 && edit.page <= doc.count(), "error.pdf.range");
            const auto index = static_cast<std::size_t>(edit.page - 1);
            require(!seen[index], "error.pdf.range");
            seen[index] = true;
            indexes.push_back(edit.page - 1);
        }
        report(control, "notice.pdf.editing", 0, pages.size());
        import(api, target.get(), doc, indexes, 0, control);
        for (std::size_t index = 0; index < pages.size(); ++index) {
            report(control, "notice.pdf.editing", index, pages.size());
            const int rotate = pages[index].quarterTurns % 4;
            if (!rotate) continue;
            const auto page = loadPage(api, target.get(), static_cast<int>(index));
            const int current = api.FPDFPage_GetRotation(page.get());
            require(current >= 0 && current <= 3, "error.pdf.page");
            api.FPDFPage_SetRotation(page.get(), (current + rotate + 4) % 4);
        }
        Outputs outputs(output.parent_path());
        const auto path = outputs.add(output.filename());
        save(api, target.get(), path, control);
        result.notices.push_back("notice.pdf.page_structure");
        report(control, "notice.pdf.editing", pages.size(), pages.size());
        result.value = outputs.commit(control);
    });
}

Files watermark(const Engines& engines, const Path& source, const Path& output, const Overlay& options,
    const Control& control) noexcept {
    return overlay(engines, source, output, options, nullptr, control);
}

Files numberPages(const Engines& engines, const Path& source, const Path& output, const Numbering& options,
    const Control& control) noexcept {
    return overlay(engines, source, output, options.style, &options, control);
}

Files addOcrLayer(const Engines& engines, const Path& source, const Path& output, std::span<const OcrPage> pages,
    const Path& suppliedFont, const Control& control) noexcept {
    return guarded<Paths>(control, [&](Files& result) {
        Pdfium api(engines.pdfium, control);
        const Document doc(api, {source}, control);
        plain(api, doc.get());
        require(!pages.empty() && pages.size() <= static_cast<std::size_t>(doc.count()), "error.pdf.range");
        std::vector<bool> seen(static_cast<std::size_t>(doc.count()));
        std::size_t words = 0;
        std::size_t bytes = 0;
        for (const auto& page : pages) {
            require(page.page >= 1 && page.page <= doc.count(), "error.pdf.range");
            const auto index = static_cast<std::size_t>(page.page - 1);
            require(!seen[index], "error.pdf.range");
            seen[index] = true;
            require(page.words.size() <= 500'000 - words, "error.pdf.limit");
            words += page.words.size();
            for (const auto& word : page.words) {
                require(word.text.size() <= (32u << 20) - bytes, "error.pdf.limit");
                bytes += word.text.size();
            }
        }
        require(words > 0, "error.pdf.ocr");
        const auto font = loadFont(api, doc.get(), suppliedFont, control);
        Outputs outputs(output.parent_path());
        const auto path = outputs.add(output.filename());
        for (std::size_t index = 0; index < pages.size(); ++index) {
            report(control, "notice.pdf.editing", index, pages.size());
            insertOcrPage(api, doc, font.get(), pages[index], control);
        }
        save(api, doc.get(), path, control);
        report(control, "notice.pdf.editing", pages.size(), pages.size());
        result.value = outputs.commit(control);
    });
}

}

