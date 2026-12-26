#include "pdf/pdf.h"

#include <windows.h>

#include <array>
#include <cmath>
#include <fstream>
#include <format>
#include <iostream>
#include <iterator>
#include <stdexcept>

namespace {

using namespace mt::pdf;
using Path = std::filesystem::path;

void expect(bool condition, std::string_view description) {
    if (!condition) throw std::runtime_error(std::string(description));
}

template<class T>
T value(Result<T> result) {
    if (!result) throw std::runtime_error(std::string(result.errorKey));
    return std::move(result.value);
}

Path executableFolder() {
    std::wstring path(32768, L'\0');
    const auto size = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
    expect(size > 0 && size < path.size(), "test executable path");
    path.resize(size);
    return Path(path).parent_path();
}

Path configured(const wchar_t* variable) {
    std::wstring text(32768, L'\0');
    const auto size = GetEnvironmentVariableW(variable, text.data(), static_cast<DWORD>(text.size()));
    if (!size || size >= text.size()) return {};
    text.resize(size);
    return std::filesystem::absolute(text);
}

Engines installed() {
    Engines engines{configured(L"MT_TEST_PDFIUM"), configured(L"MT_TEST_QPDF")};
    auto folder = executableFolder();
    for (;;) {
        const auto packs = folder / L".engines";
        const auto pdfium = packs / L"pdfium/bin/pdfium.dll";
        if (engines.pdfium.empty() && std::filesystem::is_regular_file(pdfium)) engines.pdfium = pdfium;
        if (engines.qpdf.empty() && std::filesystem::is_directory(packs / L"qpdf")) {
            for (const auto& entry : std::filesystem::directory_iterator(packs / L"qpdf")) {
                const auto qpdf = entry.path() / L"bin/qpdf.exe";
                if (std::filesystem::is_regular_file(qpdf)) {
                    engines.qpdf = qpdf;
                    break;
                }
            }
        }
        const auto parent = folder.parent_path();
        if (parent == folder || (!engines.pdfium.empty() && !engines.qpdf.empty())) break;
        folder = parent;
    }
    if (!std::filesystem::is_regular_file(engines.pdfium)) engines.pdfium.clear();
    if (!std::filesystem::is_regular_file(engines.qpdf)) engines.qpdf.clear();
    return engines;
}

class Folder {
public:
    Folder() : path(executableFolder() / std::format(L"mt-pdf-test-{}-{}", GetCurrentProcessId(), GetTickCount64())) {
        expect(std::filesystem::create_directory(path), "test scratch directory");
    }
    ~Folder() {
        std::error_code error;
        std::filesystem::remove_all(path, error);
    }
    Folder(const Folder&) = delete;
    Folder& operator=(const Folder&) = delete;

    Path directory(const wchar_t* name) const {
        const auto folder = path / name;
        std::filesystem::create_directory(folder);
        return folder;
    }
    const Path path;
};

std::string read(const Path& path) {
    std::ifstream stream(path, std::ios::binary);
    expect(stream.is_open(), "read fixture");
    return {std::istreambuf_iterator<char>(stream), {}};
}

void write(const Path& path, std::string_view data) {
    std::ofstream stream(path, std::ios::binary);
    stream.write(data.data(), static_cast<std::streamsize>(data.size()));
    expect(stream.good(), "write fixture");
}

std::string stream(std::string_view dict, std::string_view data) {
    return std::format("<< /Length {} {} >>\nstream\n{}\nendstream", data.size(), dict, data);
}

std::string fixture() {
    const std::string raster(160 * 160, static_cast<char>(0x72));
    const std::array objects{
        std::string("<< /Type /Catalog /Pages 2 0 R /Outlines 10 0 R >>"),
        std::string("<< /Type /Pages /Kids [3 0 R 4 0 R 5 0 R] /Count 3 >>"),
        std::string("<< /Type /Page /Parent 2 0 R /MediaBox [0 0 300 400] /Contents 7 0 R "
            "/Resources << /Font << /F 6 0 R >> /XObject << /Form 14 0 R >> >> >>"),
        std::string("<< /Type /Page /Parent 2 0 R /MediaBox [0 0 400 500] /Contents 8 0 R "
            "/Resources << /Font << /F 6 0 R >> >> >>"),
        std::string("<< /Type /Page /Parent 2 0 R /MediaBox [0 0 500 600] /Contents 9 0 R "
            "/Resources << /Font << /F 6 0 R >> >> >>"),
        std::string("<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica >>"),
        stream("", "BT /F 12 Tf 30 290 Td (Second paragraph.) Tj ET\n"
            "BT /F 12 Tf 30 360 Td (First para-) Tj 0 -15 Td (graph.) Tj ET\nq 100 0 0 100 50 50 cm /Form Do Q"),
        stream("", "BT /F 12 Tf 50 440 Td (Second page.) Tj ET"),
        stream("", "BT /F 12 Tf 50 540 Td (Third page.) Tj ET"),
        std::string("<< /Type /Outlines /First 11 0 R /Last 12 0 R /Count 2 >>"),
        std::string("<< /Title (Introduction) /Parent 10 0 R /Next 12 0 R /Dest [3 0 R /Fit] >>"),
        std::string("<< /Title (Closing) /Parent 10 0 R /Prev 11 0 R /Dest [5 0 R /Fit] >>"),
        stream("/Type /XObject /Subtype /Image /Width 160 /Height 160 /ColorSpace /DeviceGray /BitsPerComponent 8", raster),
        stream("/Type /XObject /Subtype /Form /BBox [0 0 1 1] /Resources << /XObject << /I 13 0 R >> >>", "/I Do"),
        std::string("<< /Title (MultiTool PDF fixture) >>")
    };

    std::string pdf = "%PDF-1.4\n%\xe2\xe3\xcf\xd3\n";
    std::string xref = std::format("xref\n0 {}\n0000000000 65535 f \n", objects.size() + 1);
    for (std::size_t index = 0; index < objects.size(); ++index) {
        xref += std::format("{:010} 00000 n \n", pdf.size());
        pdf += std::format("{} 0 obj\n{}\nendobj\n", index + 1, objects[index]);
    }
    const auto start = pdf.size();
    pdf += xref + std::format("trailer\n<< /Size {} /Root 1 0 R /Info 15 0 R >>\nstartxref\n{}\n%%EOF\n",
        objects.size() + 1, start);
    return pdf;
}

unsigned bigEndian(std::string_view bytes, std::size_t offset) {
    unsigned sum = 0;
    for (std::size_t i = offset; i < offset + 4; ++i) sum = (sum << 8) | static_cast<unsigned char>(bytes[i]);
    return sum;
}

bool pngSize(const Path& file, unsigned width, unsigned height) {
    const auto bytes = read(file);
    return bytes.size() >= 24 && bytes.starts_with("\x89PNG\r\n\x1a\n") &&
        bigEndian(bytes, 16) == width && bigEndian(bytes, 20) == height;
}

bool close(double first, double second) {
    return std::abs(first - second) < 0.02;
}

void inspectPdf(const Engines& engines, const Path& input) {
    const auto data = value(info(engines, {input}));
    expect(data.pages.size() == 3 && close(data.pages[1].width, 400) && close(data.pages[1].height, 500) &&
        !data.encrypted && data.title == "MultiTool PDF fixture", "PDF info");
    const auto marks = value(bookmarks(engines, {input}));
    expect(marks.size() == 2 && marks[0].page == 1 && marks[1].page == 3 && marks[1].depth == 0 &&
        marks[1].title == "Closing", "bookmarks");
    const auto text = value(extractText(engines, {input}));
    if (text != "First paragraph.\n\nSecond paragraph.\n\nSecond page.\n\nThird page.")
        throw std::runtime_error("reading order, paragraphs, hyphen: " + text);
    const std::array ranges{Range{3, 3}, Range{1, 1}, Range{3, 3}};
    const auto selected = value(extractText(engines, {input}, ranges));
    expect(selected.starts_with("First paragraph.") && selected.ends_with("Third page.") &&
        selected.find("Second page.") == std::string::npos, "text page selection");
    std::cout << "PASS PDFium info, bookmarks and reading order\n";
}

void imagePdf(const Engines& engines, const Path& input, const Folder& folder) {
    const std::array range{Range{1, 1}};
    const auto png = value(render(engines, {input}, folder.directory(L"png"), {range, 72}));
    expect(png.size() == 1 && pngSize(png.front(), 300, 400), "PNG dimensions");
    const auto jpeg = value(render(engines, {input}, folder.directory(L"jpeg"), {range, 108, ImageFormat::Jpeg, 0.82}));
    expect(jpeg.size() == 1 && read(jpeg.front()).starts_with("\xff\xd8\xff"), "JPEG encoding");
    const auto embedded = value(extractImages(engines, {input}, folder.directory(L"images")));
    expect(embedded.size() == 1 && pngSize(embedded.front(), 160, 160), "embedded image in a form");
    const auto blank = extractImages(engines, {input}, folder.directory(L"no-images"), std::array{Range{2, 3}});
    expect(blank && blank.value.empty() && blank.notices == std::vector<std::string_view>{"notice.pdf.no_images"}, "empty images");
    const auto made = value(picturesToPdf(engines, std::array{embedded.front(), jpeg.front()}, folder.path / L"a4.pdf",
        {PictureOptions::Size::A4, {}, 96, 18}));
    const auto pages = value(info(engines, {made.front()})).pages;
    expect(pages.size() == 2 && close(pages.front().width, 595.28) && close(pages.front().height, 841.89), "A4 picture pages");
    const auto custom = value(picturesToPdf(engines, png, folder.path / L"custom.pdf",
        {PictureOptions::Size::Custom, {200, 120}}));
    expect(close(value(info(engines, {custom.front()})).pages.front().height, 120), "custom picture page");
    std::cout << "PASS PDFium PNG, JPEG, nested images and pictures to PDF\n";
}

void organizePdf(const Engines& engines, const Path& input, const Folder& folder) {
    const std::array order{PageEdit{3, -1}, PageEdit{1, 1}};
    const auto organized = value(organize(engines, input, folder.path / L"ordered.pdf", order));
    const auto data = value(info(engines, {organized.front()}));
    expect(data.pages.size() == 2 && close(data.pages[0].width, 600) && close(data.pages[0].height, 500) &&
        close(data.pages[1].width, 400) && close(data.pages[1].height, 300), "reorder, rotate and delete");
    const auto merged = value(merge(engines, std::array{organized.front(), input}, folder.path / L"merged.pdf"));
    expect(value(info(engines, {merged.front()})).pages.size() == 5, "merge");
    expect(value(extractText(engines, {merged.front()})).find("Second page.") != std::string::npos, "merge retains content");

    const std::array ranges{Range{2, 3}, Range{1, 1}};
    const auto byRange = value(split(engines, input, folder.directory(L"ranges"), {SplitOptions::Mode::Ranges, ranges}));
    expect(byRange.size() == 2 && value(info(engines, {byRange.front()})).pages.size() == 2 &&
        value(extractText(engines, {byRange.front()})) == "Second page.\n\nThird page.", "split by range");
    const auto every = value(split(engines, input, folder.directory(L"every"), {SplitOptions::Mode::Every, {}, 2}));
    expect(every.size() == 2 && value(extractText(engines, {every.back()})) == "Third page.", "split every N");
    const auto marks = value(split(engines, input, folder.directory(L"marks"), {SplitOptions::Mode::Bookmarks}));
    expect(marks.size() == 2 && value(info(engines, {marks.front()})).pages.size() == 2 &&
        value(extractText(engines, {marks.back()})) == "Third page.", "split by bookmarks");
    std::cout << "PASS PDFium merge, split in three modes, delete, rotate and reorder\n";
}

void overlayPdf(const Engines& engines, const Path& input, const Folder& folder) {
    const std::array target{Range{2, 2}};
    Overlay style{"Проверено", {}, target, 24, 0x533392, 130};
    const auto marked = value(watermark(engines, input, folder.path / L"watermark.pdf", style));
    expect(value(extractText(engines, {marked.front()}, target)).find("Проверено") != std::string::npos, "Cyrillic watermark");
    style.text = "Страница ";
    const auto numbered = value(numberPages(engines, marked.front(), folder.path / L"numbered.pdf", {style, 10, 22}));
    expect(value(extractText(engines, {numbered.front()}, target)).find("Страница 11") != std::string::npos, "Cyrillic numbering");

    const std::array words{mt::ocr::Word{"Скрытый", {30, 90, 70, 22}}, mt::ocr::Word{"текст", {115, 90, 52, 22}}};
    const std::array ocrPages{OcrPage{2, 400, 500, words}};
    const auto layered = value(addOcrLayer(engines, input, folder.path / L"searchable.pdf", ocrPages));
    expect(value(extractText(engines, {layered.front()}, target)).find("Скрытый текст") != std::string::npos, "searchable OCR layer");
    const auto before = value(render(engines, {input}, folder.directory(L"before"), {target, 72}));
    const auto after = value(render(engines, {layered.front()}, folder.directory(L"after"), {target, 72}));
    expect(read(before.front()) == read(after.front()), "OCR must remain invisible");
    const auto visible = value(render(engines, {numbered.front()}, folder.directory(L"visible"), {target, 72}));
    expect(read(visible.front()) != read(before.front()), "overlays visible");
    std::cout << "PASS PDFium Cyrillic overlays and invisible OCR layer\n";
}

void failurePdf(const Engines& engines, const Path& input, const Folder& folder) {
    const auto cancelFolder = folder.directory(L"cancel");
    std::stop_source stop;
    Control control{stop.get_token(), [&](const Progress& progress) {
        if (progress.fraction > 0) stop.request_stop();
    }};
    const auto cancelled = render(engines, {input}, cancelFolder, {}, control);
    expect(cancelled.cancelled() && std::filesystem::is_empty(cancelFolder), "cancel cleans staged output");
    const auto raceFolder = folder.directory(L"collision");
    const auto existing = raceFolder / L"page-00002.png";
    write(existing, "existing");
    const auto collision = render(engines, {input}, raceFolder);
    expect(collision.errorKey == "error.pdf.exists" && read(existing) == "existing" &&
        !std::filesystem::exists(raceFolder / L"page-00001.png"), "no overwrite or partial output");
    expect(render(engines, {input}, cancelFolder, {std::array{Range{0, 2}}}).errorKey == "error.pdf.range", "invalid range");
    expect(render(engines, {input}, cancelFolder, {{}, 0}).errorKey == "error.pdf.dpi", "invalid DPI");
    const auto invalid = folder.path / L"invalid.pdf";
    write(invalid, "not a pdf");
    expect(info(engines, {invalid}).errorKey == "error.pdf.invalid", "malformed PDF");
    const Control expired{{}, {}, std::chrono::steady_clock::now()};
    expect(info(engines, {input}, expired).errorKey == "error.pdf.timeout", "deadline");
    std::cout << "PASS PDFium cancellation, deadline, malformed input and no overwrite\n";
}

void qpdfTests(const Engines& engines, const Path& input, const Folder& folder) {
    const std::string fixtureUser = " fixture user @tést ";
    const std::string fixtureOwner = "fixture owner Ж";
    const auto locked = value(protect(engines, input, folder.path / L"protected.pdf", fixtureUser, fixtureOwner));
    expect(read(locked.front()).find("/Encrypt") != std::string::npos, "encrypted trailer");
    const auto rejected = unprotect(engines, {locked.front(), "fixture incorrect"}, folder.path / L"wrong.pdf");
    expect(!rejected && !std::filesystem::exists(folder.path / L"wrong.pdf"), "incorrect password rejected");
    const auto clear = value(unprotect(engines, {locked.front(), fixtureUser}, folder.path / L"clear.pdf"));
    expect(read(clear.front()).find("/Encrypt") == std::string::npos, "decrypted trailer");
    if (!engines.pdfium.empty()) {
        expect(info(engines, {locked.front()}).errorKey == "error.pdf.password", "PDFium password required");
        expect(value(info(engines, {locked.front(), fixtureUser})).encrypted, "PDFium reads protected file");
        expect(!value(info(engines, {clear.front()})).encrypted, "qpdf / PDFium round trip");
    }
    std::cout << "PASS qpdf protect and unprotect with known passwords via stdin\n";

    const auto small = value(compress(engines, input, folder.path / L"small.pdf", 65));
    expect(std::filesystem::file_size(small.front()) < std::filesystem::file_size(input), "compression shrinks fixture");
    const auto repeated = value(compress(engines, small.front(), folder.path / L"small-again.pdf", 100));
    expect(std::filesystem::file_size(repeated.front()) <= std::filesystem::file_size(small.front()), "compression never grows");
    const auto web = value(linearize(engines, input, folder.path / L"linear.pdf"));
    expect(read(web.front()).substr(0, 300).find("/Linearized") != std::string::npos, "linearization dictionary");

    const auto damaged = folder.path / L"damaged.pdf";
    auto bytes = read(input);
    const auto xref = bytes.rfind("startxref\n");
    expect(xref != std::string::npos, "fixture xref");
    bytes[xref + std::string_view("startxref\n").size()] = '9';
    write(damaged, bytes);
    const auto fixed = repair(engines, damaged, folder.path / L"repaired.pdf");
    expect(fixed && fixed.notices == std::vector<std::string_view>{"notice.pdf.qpdf_warnings"}, "repair damaged xref");
    if (!engines.pdfium.empty()) expect(value(info(engines, {fixed.value.front()})).pages.size() == 3, "repaired page count");
    const auto invalid = folder.path / L"bad-qpdf.pdf";
    write(invalid, "bad PDF");
    expect(!compress(engines, invalid, folder.path / L"bad-output.pdf") &&
        !std::filesystem::exists(folder.path / L"bad-output.pdf"), "invalid input is not copied");
    std::cout << "PASS qpdf compression, linearization and xref repair\n";
}

}

int main(int argc, char** argv) {
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
    try {
        const auto engines = installed();
        const std::string_view mode = argc == 2 ? argv[1] : "all";
        expect(mode == "all" || mode == "pdfium" || mode == "qpdf", "unknown test group");
        const bool pdfium = mode != "qpdf" && !engines.pdfium.empty();
        const bool qpdf = mode != "pdfium" && !engines.qpdf.empty();
        if (mode != "qpdf" && !pdfium) std::cout << "skipped: PDFium\n";
        if (mode != "pdfium" && !qpdf) std::cout << "skipped: qpdf\n";
        if (!pdfium && !qpdf) return 77;
        const Folder folder;
        const auto input = folder.path / L"Образец 100%.pdf";
        write(input, fixture());
        if (pdfium) {
            inspectPdf(engines, input);
            imagePdf(engines, input, folder);
            organizePdf(engines, input, folder);
            overlayPdf(engines, input, folder);
            failurePdf(engines, input, folder);
        }
        if (qpdf) qpdfTests(engines, input, folder);
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "FAIL PDF: " << error.what() << '\n';
        return 1;
    }
}
