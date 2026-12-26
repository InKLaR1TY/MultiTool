#include "convert.h"

#include "books.h"
#include "docx_text.h"
#include "legacy_read.h"
#include "odt_rtf.h"
#include "read.h"
#include "slides.h"
#include "write.h"

#include "formats/encoding.h"
#include "formats/html.h"
#include "formats/markdown.h"
#include "print/print.h"
#include "shared/strings.h"

#include <windows.h>
#include <objbase.h>

#include <algorithm>
#include <cwctype>

namespace mt::documents {
namespace {

std::wstring extension(const std::filesystem::path& path) {
    auto text = path.extension().wstring();
    std::ranges::transform(text, text.begin(), [](wchar_t letter) { return static_cast<wchar_t>(std::towlower(letter)); });
    return text;
}

class WorkFolder {
public:
    WorkFolder() {
        GUID id{};
        wchar_t name[40]{};
        if (FAILED(CoCreateGuid(&id)) || !StringFromGUID2(id, name, 40)) return;
        std::error_code error;
        auto folder = std::filesystem::temp_directory_path(error) / (std::wstring(L"MultiTool-document-") + name);
        if (!error && std::filesystem::create_directory(folder, error)) path_ = std::move(folder);
    }
    ~WorkFolder() {
        std::error_code error;
        if (!path_.empty()) std::filesystem::remove_all(path_, error);
    }
    WorkFolder(const WorkFolder&) = delete;
    WorkFolder& operator=(const WorkFolder&) = delete;
    const std::filesystem::path& path() const { return path_; }

private:
    std::filesystem::path path_;
};

Result<std::filesystem::path> writeFile(const std::filesystem::path& path, formats::ByteView bytes) {
    auto file = formats::OutputFile::create(path);
    if (!file) return file.error();
    if (auto written = (*file)->write(bytes); !written) return written.error();
    return (*file)->commit();
}

Result<std::filesystem::path> printPages(const PageMarkup& page, const PageSetup& setup, const std::filesystem::path& output, const ConvertOptions& options) {
    const WorkFolder work;
    if (work.path().empty()) return Error{"error.documents.work_folder", {}};
    if (auto written = writeFile(work.path() / L"page.html", formats::asBytes(page.html)); !written) return written.error();
    for (const auto& file : page.files) {
        if (auto written = writeFile(work.path() / file.name, file.bytes); !written) return written.error();
    }
    const auto printed = printToPdf(work.path(), L"page.html", work.path() / L"out.pdf", setup, options.patience, options.stop);
    if (!printed.ok()) return Error{printed.errorKey == "error.cancelled" ? std::string(formats::cancelledKey) : printed.errorKey, printed.detail};
    auto source = formats::InputFile::open(work.path() / L"out.pdf");
    if (!source) return source.error();
    auto target = formats::OutputFile::create(output);
    if (!target) return target.error();
    if (auto copied = formats::copyAll(**source, **target, options.stop); !copied) return copied.error();
    return (*target)->commit();
}

constexpr double millimetres = 25.4 / 72;

Result<std::filesystem::path> writePdf(Document& document, const std::filesystem::path& output, const ConvertOptions& options) {
    const auto& own = document.page;
    const PageSetup setup{own.widthPt * millimetres, own.heightPt * millimetres, own.topPt * millimetres, own.rightPt * millimetres,
        own.bottomPt * millimetres, own.leftPt * millimetres, true};
    auto done = printPages(styledHtml(document, false), setup, output, options);
    if (done) document.notice("notice.documents.layout");
    return done;
}

std::string titleOf(const std::filesystem::path& input) {
    return wideToUtf8(input.stem().native()).value_or("");
}

Result<Converted> printHtml(Document& document, const std::filesystem::path& input, const std::filesystem::path& output, const ConvertOptions& options) {
    const auto bytes = formats::readFileBytes(input, std::uint64_t{128} << 20);
    if (!bytes) return bytes.error();
    const auto text = formats::decodeHtml(*bytes);
    if (!text) return text.error();
    auto html = text->utf8;
    const auto lower = [&] {
        auto copy = html.substr(0, 65536);
        std::ranges::transform(copy, copy.begin(), [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c; });
        return copy;
    }();
    const auto after = [&](std::string_view tag) {
        const auto at = lower.find(tag);
        const auto end = at == lower.npos ? at : lower.find('>', at);
        return end == lower.npos ? lower.npos : end + 1;
    };
    auto place = after("<head>");
    if (place == lower.npos) place = after("<head ");
    if (place == lower.npos) place = after("<html");
    if (place == lower.npos) place = after("<!doctype");
    if (place == lower.npos) place = 0;
    std::string head = "<base href=\"" + std::string(printResources) + "\">";
    if (lower.find("<title") == lower.npos) head += "<title>" + formats::escapeHtml(document.title) + "</title>";
    html.insert(place, head);
    PageMarkup page;
    page.html = "\xef\xbb\xbf" + html;
    std::error_code error;
    auto folder = std::filesystem::absolute(input, error).parent_path().native();
    if (folder.starts_with(L"\\\\?\\UNC\\")) folder.replace(0, 8, L"\\\\");
    else if (folder.starts_with(L"\\\\?\\")) folder.erase(0, 4);
    PageSetup setup;
    setup.resources = folder;
    auto done = printPages(page, setup, output, options);
    if (!done) return done.error();
    std::erase_if(document.notices, [](const Notice& notice) { return notice.key != "notice.documents.external_picture" && notice.key != "notice.documents.broken_picture"; });
    return Converted{std::move(*done), std::move(document.notices)};
}

bool slides(const std::filesystem::path& input) {
    const auto type = extension(input);
    return type == L".pptx" || type == L".pptm" || type == L".odp";
}

Result<Presentation> openSlides(const std::filesystem::path& input, std::stop_token stop) {
    SlideOptions options;
    options.read.stop = stop;
    return readSlides(input, options);
}

Result<Converted> showSlides(const std::filesystem::path& input, const std::filesystem::path& output, const ConvertOptions& options) {
    auto deck = openSlides(input, options.stop);
    if (!deck) return deck.error();
    if (deck->title.empty()) deck->title = titleOf(input);
    const bool pdf = extension(output) == L".pdf";
    const auto page = slidesHtml(*deck, !pdf);
    const PageSetup setup{deck->widthPt * millimetres, deck->heightPt * millimetres, 0, 0, 0, 0, true};
    auto done = pdf ? printPages(page, setup, output, options) : writeFile(output, formats::asBytes(page.html));
    if (!done) return done.error();
    return Converted{std::move(*done), std::move(deck->notices)};
}

}

Result<Document> readDocument(const std::filesystem::path& input, std::stop_token stop) {
    ReadOptions options;
    options.stop = stop;
    const auto type = extension(input);
    if (type == L".docx" || type == L".docm" || type == L".dotx") return readDocx(input, options);
    if (type == L".doc") return readDoc(input, options);
    if (type == L".ppt") return readPpt(input, options);
    if (slides(input)) {
        const auto deck = openSlides(input, stop);
        if (!deck) return deck.error();
        return slidesDocument(*deck);
    }
    if (type == L".html" || type == L".htm") return readHtml(input, options);
    if (type == L".md" || type == L".markdown") return readMarkdown(input, options);
    if (type == L".txt") return readText(input, options);
    if (type == L".odt" || type == L".ott" || type == L".fodt") return readOdt(input, options);
    if (type == L".rtf") return readRtf(input, options);
    if (type == L".epub") return readEpub(input, options);
    if (type == L".fb2" || type == L".zip") return readFb2(input, options);
    return Error{"error.documents.input_type", {}};
}

Result<Converted> writeDocument(Document document, const std::filesystem::path& output, const ConvertOptions& options) {
    const auto type = extension(output);
    if (type == L".epub") return writeEpub(std::move(document), output, options);
    if (type == L".docx") return writeDocx(document, output, options.stop);
    if (type == L".fb2") return writeFb2(std::move(document), output, options);
    if (type == L".odt") return writeOdt(document, output, options);
    if (type == L".rtf") return writeRtf(document, output, options);
    Result<std::filesystem::path> done = Error{"error.documents.output_type", {}};
    if (type == L".pdf") done = writePdf(document, output, options);
    else if (type == L".html" || type == L".htm") done = writeFile(output, formats::asBytes(styledHtml(document, true).html));
    else if (type == L".md" || type == L".txt") {
        const auto html = semanticHtml(document, {});
        if (type == L".md") {
            formats::ToMarkdownOptions markdown;
            markdown.stop = options.stop;
            const auto text = formats::htmlToMarkdown(html, markdown);
            if (!text) return text.error();
            done = writeFile(output, formats::asBytes(*text));
        } else {
            formats::HtmlParseOptions parse;
            parse.fragment = true;
            parse.stop = options.stop;
            const auto tree = formats::parseHtml(html, parse);
            if (!tree) return tree.error();
            done = writeFile(output, formats::asBytes(formats::withLineEndings(formats::htmlToText(*tree), formats::LineEnding::CrLf)));
        }
        if (!document.pictures.empty()) document.notice("notice.documents.pictures_lost");
    }
    if (!done) return done.error();
    return Converted{std::move(*done), std::move(document.notices)};
}

Result<Converted> convertDocument(const std::filesystem::path& input, const std::filesystem::path& output, const ConvertOptions& options) {
    const auto target = extension(output);
    if (slides(input) && (target == L".pdf" || target == L".html" || target == L".htm")) return showSlides(input, output, options);
    auto document = readDocument(input, options.stop);
    if (!document) return document.error();
    if (document->title.empty()) document->title = titleOf(input);
    const auto source = extension(input);
    if (source == L".html" || source == L".htm") {
        if (target == L".pdf") return printHtml(*document, input, output, options);
    }
    if (source != L".docx" && source != L".docm" && source != L".dotx" && source != L".doc" && source != L".odt" && source != L".ott" &&
        source != L".fodt" && source != L".rtf" && source != L".txt" && source != L".ppt" && !slides(input)) dressPlain(*document);
    return writeDocument(std::move(*document), output, options);
}

}
