#include "parts.h"

#include "convert/formats.h"
#include "documents/convert.h"
#include "ocr/ocr.h"
#include "pdf/pdf.h"
#include "shared/strings.h"

#include <windows.h>
#include <bcrypt.h>

#include <algorithm>
#include <array>
#include <format>
#include <charconv>
#include <deque>
#include <fstream>
#include <map>

namespace mt::converters {
namespace {

using Path = std::filesystem::path;

pdf::Engines pdfEngines() {
    return {engine("pdfium"), engine("qpdf")};
}

pdf::Control control(std::stop_token stop, std::function<void(double)> report) {
    pdf::Control settings;
    settings.stop = stop;
    if (report) settings.progress = [report = std::move(report)](const pdf::Progress& now) { report(now.fraction); };
    return settings;
}

pdf::Control control(const FileJob& job) {
    return control(job.stop, job.progress ? [&job](double part) { job.progress({part, std::nullopt}); } : std::function<void(double)>{});
}

pdf::Control control(const ActionContext& context) {
    return control(context.stop, context.progress ? [&context](double part) { context.progress({part, {}, {}}); } : std::function<void(double)>{});
}

template<class Value>
std::string noticeOf(const pdf::Result<Value>& result) {
    return result.notices.empty() ? std::string{} : std::string(result.notices.front());
}

ActionResult finish(pdf::Files done) {
    if (!done) {
        auto result = toolFailed(done.errorKey);
        result.cancelled = done.cancelled();
        return result;
    }
    auto result = toolDone(std::move(done.value));
    for (const auto key : done.notices) result.notices.push_back({std::string(key), {}});
    return result;
}

std::optional<std::vector<pdf::Range>> parsePages(std::string_view text, int count) {
    std::vector<pdf::Range> ranges;
    const auto number = [&](std::string_view part, int fallback) -> std::optional<int> {
        while (!part.empty() && part.front() == ' ') part.remove_prefix(1);
        while (!part.empty() && part.back() == ' ') part.remove_suffix(1);
        if (part.empty()) return fallback;
        int value = 0;
        const auto parsed = std::from_chars(part.data(), part.data() + part.size(), value);
        if (parsed.ec != std::errc{} || parsed.ptr != part.data() + part.size() || value < 1 || value > count) return std::nullopt;
        return value;
    };
    while (!text.empty()) {
        const auto comma = text.find_first_of(",;");
        const auto item = text.substr(0, comma);
        text = comma == text.npos ? std::string_view{} : text.substr(comma + 1);
        if (item.find_first_not_of(' ') == item.npos) continue;
        const auto dash = item.find('-');
        const auto first = number(item.substr(0, dash), 1);
        const auto last = dash == item.npos ? first : number(item.substr(dash + 1), count);
        if (!first || !last || *first > *last) return std::nullopt;
        ranges.push_back({*first, *last});
    }
    if (ranges.empty()) return std::nullopt;
    return ranges;
}

std::string ownerPassword() {
    std::array<unsigned char, 24> bytes{};
    if (!BCRYPT_SUCCESS(BCryptGenRandom(nullptr, bytes.data(), static_cast<ULONG>(bytes.size()), BCRYPT_USE_SYSTEM_PREFERRED_RNG))) return {};
    std::string text;
    for (const auto byte : bytes) text += std::format("{:02x}", byte);
    return text;
}

Path textFont() {
    wchar_t folder[MAX_PATH]{};
    const auto size = GetWindowsDirectoryW(folder, MAX_PATH);
    return size && size < MAX_PATH ? Path(folder) / L"Fonts" / L"arial.ttf" : Path{};
}

Path newFolder(const ActionContext& context, std::wstring_view suffix) {
    const auto folder = beside(context, suffix, L"");
    std::error_code error;
    return !folder.empty() && std::filesystem::create_directory(folder, error) ? folder : Path{};
}

ActionResult intoFolder(const ActionContext& context, std::wstring_view suffix, const std::function<pdf::Files(const Path&)>& work) {
    const auto folder = newFolder(context, suffix);
    if (folder.empty()) return toolFailed("error.convert.output");
    auto result = finish(work(folder));
    std::error_code error;
    if (!result.ok || result.outputs.empty()) std::filesystem::remove(folder, error);
    return result;
}

ActionResult recognise(const ActionContext& context, const pdf::Engines& engines, const Path& input) {
    const auto pages = pdf::info(engines, {input, {}}, {});
    if (!pages) return toolFailed(pages.errorKey);
    const auto count = static_cast<int>(pages.value.pages.size());
    const auto reading = readingOptions(context.stop);
    const WorkFolder work(outputFolder(context));
    if (work.path().empty()) return toolFailed("error.convert.output");
    std::deque<std::vector<ocr::Word>> words;
    std::vector<pdf::OcrPage> found;
    int ready = 0;
    for (int page = 1; page <= count; ++page) {
        if (context.stop.stop_requested()) return finish({{}, "error.pdf.cancelled", {}});
        const pdf::Range only{page, page};
        const auto present = pdf::extractText(engines, {input, {}}, {&only, 1}, control(context.stop, {}));
        if (present && present.value.find_first_not_of(" \r\n\t\f") != std::string::npos) {
            ++ready;
            continue;
        }
        pdf::RenderOptions drawing;
        drawing.pages = {&only, 1};
        const auto& size = pages.value.pages[static_cast<std::size_t>(page - 1)];
        constexpr double sharp = 220, largest = 2500;
        drawing.dpi = std::clamp(largest * 72 / std::max({size.width, size.height, 1.0}), 40.0, sharp);
        const auto drawn = pdf::render(engines, {input, {}}, work.path(), drawing, control(context.stop, {}));
        if (!drawn) return toolFailed(drawn.errorKey);
        std::ifstream file(drawn.value.front(), std::ios::binary);
        const std::string bytes{std::istreambuf_iterator<char>(file), {}};
        file.close();
        std::error_code error;
        std::filesystem::remove(drawn.value.front(), error);
        auto text = ocr::recognize(std::as_bytes(std::span(bytes)), reading);
        if (!text.errorKey.empty()) return toolFailed(text.errorKey);
        if (!text.words.empty()) {
            words.push_back(std::move(text.words));
            found.push_back({page, std::ceil(size.width * drawing.dpi / 72), std::ceil(size.height * drawing.dpi / 72), words.back()});
        }
        if (context.progress) context.progress({static_cast<double>(page) / (count + 1), {}, {}});
    }
    if (found.empty()) return toolFailed(ready ? "error.convert.pdf_has_text" : "error.convert.pdf_no_text");
    return finish(pdf::addOcrLayer(engines, input, beside(context, suffix("ocr"), L".pdf"), found, textFont(), control(context.stop, {})));
}

}

ConvertResult convertFromPdf(const FileJob& job) {
    const auto engines = pdfEngines();
    if (job.to == "png" || job.to == "jpg") {
        const WorkFolder work(job.output.parent_path());
        if (work.path().empty()) return failed("error.convert.output");
        pdf::RenderOptions options;
        options.dpi = 200;
        options.format = job.to == "jpg" ? pdf::ImageFormat::Jpeg : pdf::ImageFormat::Png;
        const auto drawn = pdf::render(engines, {job.input, {}}, work.path(), options, control(job));
        if (!drawn) return failed(drawn.errorKey);
        ConvertResult result;
        result.warningKey = noticeOf(drawn);
        const bool many = drawn.value.size() > 1;
        for (std::size_t index = 0; index < drawn.value.size(); ++index) {
            const auto name = job.output.stem().native() + (many ? L"-" + std::to_wstring(index + 1) : std::wstring{}) + job.output.extension().native();
            auto saved = moveTo(drawn.value[index], job.output.parent_path() / name);
            if (saved.empty()) return failed("error.convert.output");
            if (index == 0) result.output = std::move(saved);
            else result.morePages.push_back(std::move(saved));
        }
        return result;
    }
    const auto text = pdf::extractText(engines, {job.input, {}}, {}, control(job));
    if (!text) return failed(text.errorKey);
    if (text.value.find_first_not_of(" \r\n\t\f") == std::string::npos) return failed("error.convert.pdf_no_text");
    if (job.to == "txt") return saveBytes(job.output, text.value);
    const WorkFolder work(job.output.parent_path());
    if (work.path().empty()) return failed("error.convert.output");
    const auto plain = work.path() / (job.output.stem().native() + L".txt");
    if (auto saved = saveBytes(plain, text.value); !saved.errorKey.empty()) return saved;
    auto words = job;
    words.input = plain;
    words.from = "txt";
    auto result = convertWords(words);
    if (result.errorKey.empty()) result.warningKey = "notice.convert.pdf_text_only";
    return result;
}

ConvertResult convertPicture(const FileJob& job) {
    const auto done = pdf::picturesToPdf(pdfEngines(), {&job.input, 1}, freePath(job.output), {}, control(job));
    if (!done) return failed(done.errorKey);
    ConvertResult result;
    result.output = done.value.front();
    result.warningKey = noticeOf(done);
    return result;
}

ActionResult runPdfTool(std::string_view id, const ActionContext& context, const Json& params) {
    const auto engines = pdfEngines();
    std::vector<Path> files;
    for (const auto& file : context.files) files.push_back(extendedPath(std::filesystem::absolute(file)));
    const auto& input = files.front();
    const auto watch = control(context);
    const auto& password = params["password"].asString();
    if (id == "pdf.merge") return finish(pdf::merge(engines, files, freePath(outputFolder(context) / (input.stem().native() + L" + " + std::to_wstring(files.size() - 1) + L".pdf")), watch));
    if (id == "pdf.pictures") return finish(pdf::picturesToPdf(engines, files, beside(context, L"", L".pdf"), {}, watch));
    if (id == "pdf.compress") return finish(pdf::compress(engines, input, beside(context, suffix("compressed"), L".pdf"), static_cast<int>(params["quality"].asInt(75)), watch));
    if (id == "pdf.protect") return finish(pdf::protect(engines, input, beside(context, suffix("protected"), L".pdf"), password, ownerPassword(), watch));
    if (id == "pdf.unprotect") return finish(pdf::unprotect(engines, {input, password}, beside(context, suffix("open"), L".pdf"), watch));
    if (id == "pdf.repair") return finish(pdf::repair(engines, input, beside(context, suffix("repaired"), L".pdf"), watch));
    if (id == "pdf.ocr") return recognise(context, engines, input);
    if (id == "pdf.images") return intoFolder(context, suffix("images"), [&](const Path& folder) { return pdf::extractImages(engines, {input, {}}, folder, {}, watch); });
    if (id == "pdf.split") return intoFolder(context, suffix("pages"), [&](const Path& folder) {
        pdf::SplitOptions options;
        options.mode = pdf::SplitOptions::Mode::Every;
        options.every = static_cast<int>(params["every"].asInt(1));
        return pdf::split(engines, input, folder, options, watch);
    });
    if (id == "pdf.watermark") {
        const auto& text = params["text"].asString();
        pdf::Overlay style;
        style.text = text;
        style.font = textFont();
        style.rgb = 0x808080;
        style.fontSize = 72;
        style.span = 0.75;
        style.opacity = static_cast<unsigned>(std::clamp<std::int64_t>(params["opacity"].asInt(25), 1, 100) * 255 / 100);
        return finish(pdf::watermark(engines, input, beside(context, suffix("watermark"), L".pdf"), style, watch));
    }
    if (id == "pdf.number") {
        pdf::Numbering style;
        style.style.font = textFont();
        style.style.fontSize = 10;
        style.firstNumber = static_cast<int>(params["first"].asInt(1));
        return finish(pdf::numberPages(engines, input, beside(context, suffix("numbered"), L".pdf"), style, watch));
    }
    if (id != "pdf.extract" && id != "pdf.rotate") return toolFailed("error.action.unknown");
    const auto info = pdf::info(engines, {input, {}}, {});
    if (!info) return toolFailed(info.errorKey);
    const auto count = static_cast<int>(info.value.pages.size());
    std::vector<pdf::PageEdit> pages;
    if (id == "pdf.rotate") {
        const auto& angle = params["angle"].asString();
        const int turns = angle == "180" ? 2 : angle == "270" ? 3 : 1;
        for (int page = 1; page <= count; ++page) pages.push_back({page, turns});
        return finish(pdf::organize(engines, input, beside(context, suffix("rotated"), L".pdf"), pages, watch));
    }
    const auto ranges = parsePages(params["pages"].asString(), count);
    if (!ranges) return toolFailed("error.pdf.range");
    for (const auto& range : *ranges) for (int page = range.first; page <= range.last; ++page) pages.push_back({page, 0});
    return finish(pdf::organize(engines, input, beside(context, suffix("pages"), L".pdf"), pages, watch));
}

}
