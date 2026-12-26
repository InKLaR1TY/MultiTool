#include "parts.h"
#include "background.h"

#include "engines/engine_run.h"
#include "engines/engines.h"
#include "pdf/pdf.h"
#include "shared/strings.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <fstream>
#include <memory>
#include <optional>

namespace mt::converters {
namespace {

using Path = std::filesystem::path;
using Arguments = std::vector<std::wstring>;

constexpr auto patience = std::chrono::minutes(5);

ConvertResult run(std::string_view name, const Arguments& arguments, std::stop_token stop) {
    std::string last;
    const auto program = engine(name);
    if (program.empty()) return failed("error.convert.engine_absent", engineName(name));
    const auto done = runEngine(program, arguments, stop, patience, [&](std::string_view line) { if (!line.empty()) last = line.substr(0, 300); });
    if (done.cancelled) {
        ConvertResult cancelled;
        cancelled.cancelled = true;
        return cancelled;
    }
    if (!done.error.empty()) return failed("error.convert.engine_failed", done.error);
    if (done.exitCode) return failed("error.convert.picture", last);
    return {};
}

bool bad(const ConvertResult& result) { return result.cancelled || !result.errorKey.empty(); }

const Arguments withoutMetadata{L"+profile", L"!icc,*", L"+set", L"comment", L"+set", L"date:create", L"+set", L"date:modify",
    L"+set", L"date:timestamp", L"+set", L"tiff:make", L"+set", L"tiff:model", L"+set", L"tiff:artist", L"+set", L"tiff:software",
    L"+set", L"tiff:copyright", L"+set", L"tiff:document", L"+set", L"tiff:hostcomputer", L"+set", L"tiff:timestamp",
    L"-define", L"png:exclude-chunk=EXIF,iTXt,tEXt,zTXt,date,tIME"};

Path windowsFolder() {
    std::array<wchar_t, MAX_PATH> folder{};
    return std::wstring(folder.data(), GetWindowsDirectoryW(folder.data(), MAX_PATH));
}

struct Studio {
    explicit Studio(std::stop_token stopping) : work(temporaryFolder()), stop(std::move(stopping)) {}

    ConvertResult open(const Path& input, std::string_view type) {
        if (work.path().empty()) return failed("error.convert.output");
        auto name = utf8ToWide(type).value_or(L"png");
        source = work.path() / (L"in." + name);
        std::error_code error;
        std::filesystem::copy_file(input, source, error);
        if (error) return failed("error.convert.input", std::to_string(error.value()));
        if (type != "svg") return {};
        const auto drawn = work.path() / L"drawn.png";
        auto result = run("resvg", {source.native(), drawn.native()}, stop);
        source = drawn;
        return result;
    }

    struct Size { int width = 0, height = 0; };

    Size size() const {
        Size value;
        runEngine(engine("imagemagick"), {source.native() + L"[0]", L"-auto-orient", L"-format", L"%w %h\n", L"info:"}, stop, patience, [&](std::string_view line) {
            const auto space = line.find(' ');
            if (value.width || space == line.npos) return;
            std::from_chars(line.data(), line.data() + space, value.width);
            std::from_chars(line.data() + space + 1, line.data() + line.size(), value.height);
        });
        return value;
    }

    std::string ask(const wchar_t* format) const {
        std::string answer;
        runEngine(engine("imagemagick"), {source.native() + L"[0]", L"-format", std::wstring(format) + L"\n", L"info:"}, stop, patience,
            [&](std::string_view line) { if (answer.empty()) answer = line; });
        while (!answer.empty() && (answer.back() == '\r' || answer.back() == ' ')) answer.pop_back();
        return answer;
    }

    Arguments standardColors() const {
        std::error_code error;
        const auto profile = windowsFolder() / L"System32\\spool\\drivers\\color\\sRGB Color Space Profile.icm";
        if (!ask(L"%[profile:icc]").empty() && std::filesystem::exists(profile, error)) return {L"-profile", profile.native()};
        return {L"-colorspace", L"sRGB"};
    }

    ConvertResult draw(const Arguments& changes, std::string_view type, bool allFrames = false) {
        made = work.path() / (L"out." + utf8ToWide(type).value_or(L"png"));
        auto decoder = source.extension().native().substr(1) + L":";
        std::ranges::transform(decoder, decoder.begin(), towupper);
        Arguments arguments{L"-limit", L"memory", L"1GiB", L"-limit", L"map", L"2GiB",
            decoder + source.native() + (allFrames ? L"" : L"[0]"), L"-auto-orient"};
        if (allFrames && source.extension() != L".tiff") arguments.emplace_back(L"-coalesce");
        if (type == "jpg" || type == "bmp") arguments.insert(arguments.end(), {L"-background", L"white", L"-alpha", L"remove"});
        arguments.insert(arguments.end(), changes.begin(), changes.end());
        arguments.push_back(made.native());
        return run("imagemagick", arguments, stop);
    }

    bool severalFrames() const {
        std::string first;
        runEngine(engine("imagemagick"), {L"identify", L"-ping", L"-format", L"%n\n", source.native()}, stop, patience,
            [&](std::string_view line) { if (first.empty()) first = line; });
        return !first.empty() && first != "1";
    }

    ConvertResult keep(const Path& wanted) const {
        const WorkFolder near_(wanted.parent_path());
        const auto staged = near_.path() / wanted.filename();
        std::error_code error;
        if (near_.path().empty() || !std::filesystem::copy_file(made, staged, error)) return failed("error.convert.output", std::to_string(error.value()));
        ConvertResult result;
        result.output = moveTo(staged, wanted);
        return result.output.empty() ? failed("error.convert.output") : result;
    }

    WorkFolder work;
    std::stop_token stop;
    Path source, made;
};

std::wstring quality(std::string_view type) {
    return type == "avif" ? L"65" : type == "webp" ? L"85" : type == "png" ? L"75" : L"92";
}

struct Cut { int width = 0, height = 0, left = -1, top = 0; bool ratio = false, edges = false; };

std::optional<Cut> parseCut(std::string_view text) {
    std::string value;
    for (const char ch : text) if (ch != ' ') value += static_cast<char>(ch >= 'A' && ch <= 'Z' ? ch + 32 : ch);
    for (const std::string_view cross : {"×", "х", "Х", "*"}) for (auto at = value.find(cross); at != value.npos; at = value.find(cross)) value.replace(at, cross.size(), "x");
    Cut cut;
    for (const std::string_view word : {"поля", "Поля", "ПОЛЯ", "trim", "borders"}) if (value == word) {
        cut.edges = true;
        return cut;
    }
    std::array<int, 4> numbers{};
    std::string signs;
    const char* at = value.data();
    const char* end = at + value.size();
    std::size_t count = 0;
    for (; count < numbers.size(); ++count) {
        const auto read = std::from_chars(at, end, numbers[count]);
        if (read.ec != std::errc{} || numbers[count] < 0 || numbers[count] > 100000) return std::nullopt;
        at = read.ptr;
        if (at == end) { ++count; break; }
        signs += *at++;
        if (at == end) return std::nullopt;
    }
    if (at != end || numbers[0] < 1 || numbers[1] < 1) return std::nullopt;
    cut.width = numbers[0];
    cut.height = numbers[1];
    if (count == 2 && signs == ":") cut.ratio = true;
    else if (count == 4 && signs == "x++") {
        cut.left = numbers[2];
        cut.top = numbers[3];
    } else if (count != 2 || signs != "x") return std::nullopt;
    return cut;
}

std::wstring caption(std::string_view text) {
    std::wstring result;
    for (const auto ch : utf8ToWide(text).value_or(L"")) {
        if (ch < 32) result += L' ';
        else {
            if (ch == L'%') result += L'%';
            if (ch == L'\\' || (ch == L'@' && result.empty())) result += L'\\';
            result += ch;
        }
    }
    return result;
}

std::optional<std::wstring> fontFor(const std::wstring& text) {
    struct Face { const wchar_t* name; const wchar_t* file; };
    constexpr Face faces[]{{L"Segoe UI", L"segoeuib.ttf"}, {L"Arial", L"arialbd.ttf"}, {L"Microsoft YaHei", L"msyhbd.ttc"}, {L"Yu Gothic", L"YuGothB.ttc"},
        {L"Malgun Gothic", L"malgunbd.ttf"}, {L"Microsoft JhengHei", L"msjhbd.ttc"}, {L"Nirmala UI", L"NirmalaB.ttf"}, {L"Leelawadee UI", L"LeelaUIb.ttf"},
        {L"Segoe UI Symbol", L"seguisym.ttf"}};
    std::wstring wanted;
    for (const auto ch : text) if (ch != L' ') wanted += ch;
    const auto dc = CreateCompatibleDC(nullptr);
    std::optional<std::wstring> found;
    for (const auto& face : faces) {
        const auto file = windowsFolder() / L"Fonts" / face.file;
        std::error_code error;
        if (!std::filesystem::exists(file, error)) continue;
        const auto font = CreateFontW(-32, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_TT_ONLY_PRECIS, 0, 0, 0, face.name);
        const auto old = SelectObject(dc, font);
        std::vector<WORD> glyphs(wanted.size(), 0xFFFF);
        const auto count = GetGlyphIndicesW(dc, wanted.c_str(), static_cast<int>(wanted.size()), glyphs.data(), GGI_MARK_NONEXISTING_GLYPHS);
        const bool whole = count != GDI_ERROR && std::ranges::find(glyphs, WORD(0xFFFF)) == glyphs.end();
        SelectObject(dc, old);
        DeleteObject(font);
        if (whole) {
            found = file.generic_wstring();
            break;
        }
    }
    DeleteDC(dc);
    return found;
}

ActionResult finish(ConvertResult result) {
    if (!bad(result)) return toolDone({std::move(result.output)});
    auto failure = toolFailed(result.errorKey, std::move(result.errorDetail));
    failure.cancelled = result.cancelled;
    return failure;
}

}

ConvertResult convertDrawing(const FileJob& job) {
    Studio studio(job.stop);
    if (auto opened = studio.open(job.input, job.from); bad(opened)) return opened;
    const bool pdf = job.to == "pdf";
    const std::string type = pdf ? "png" : job.to;
    Arguments changes{L"-colorspace", L"sRGB", L"-quality", quality(type)};
    if (type == "ico") changes = {L"-resize", L"256x256>"};
    if (auto drawn = studio.draw(changes, type); bad(drawn)) return drawn;
    if (!pdf) {
        auto saved = studio.keep(job.output);
        if (!bad(saved) && (job.from == "gif" || job.from == "tiff" || job.from == "webp") && studio.severalFrames())
            saved.warningKey = "notice.convert.first_frame";
        return saved;
    }
    pdf::Control control;
    control.stop = job.stop;
    const auto book = pdf::picturesToPdf({engine("pdfium"), {}}, {&studio.made, 1}, freePath(job.output), {}, control);
    if (!book) return failed(book.errorKey);
    ConvertResult result;
    result.output = book.value.front();
    return result;
}

ActionResult joinImages(const ActionContext& context, const Json& params) {
    const auto& side = params["side"].asString();
    if (side != "down" && side != "right") return toolFailed("error.action.params");
    const bool down = side == "down";
    if (context.files.size() < 2) return toolFailed("error.action.params");
    if (context.files.size() > 200) return toolFailed("error.convert.too_many", "200");
    std::vector<std::unique_ptr<Studio>> parts;
    int common = 0;
    for (const auto& file : context.files) {
        const auto input = extendedPath(std::filesystem::absolute(file));
        const auto type = detectFormat(input);
        if (type.empty()) return toolFailed("error.convert.input");
        auto& part = parts.emplace_back(std::make_unique<Studio>(context.stop));
        const auto blame = [&](ConvertResult result) {
            result.errorDetail = wideToUtf8(Path(file).filename().native()).value_or("");
            return finish(std::move(result));
        };
        if (auto opened = part->open(input, type); bad(opened)) return blame(std::move(opened));
        auto changes = part->standardColors();
        changes.insert(changes.end(), {L"+profile", L"icc"});
        if (auto drawn = part->draw(changes, "png"); bad(drawn)) return blame(std::move(drawn));
        part->source = part->made;
        const auto size = part->size();
        const int edge = down ? size.width : size.height;
        if (edge < 1) return toolFailed("error.convert.picture");
        common = common ? std::min(common, edge) : edge;
        if (context.progress) context.progress({0.8 * static_cast<double>(parts.size()) / static_cast<double>(context.files.size()), {}, {}});
    }
    const auto first = detectFormat(extendedPath(std::filesystem::absolute(context.files.front())));
    const std::string to = first == "jpg" || first == "heic" ? "jpg" : "png";
    auto& studio = *parts.front();
    studio.made = studio.work.path() / (L"joined." + utf8ToWide(to).value());
    Arguments arguments{L"-limit", L"memory", L"1GiB", L"-limit", L"map", L"2GiB"};
    for (const auto& part : parts) arguments.push_back(L"PNG:" + part->source.native());
    const auto edge = std::to_wstring(common);
    if (to == "jpg") arguments.insert(arguments.end(), {L"-background", L"white", L"-alpha", L"remove"});
    else arguments.insert(arguments.end(), {L"-background", L"none"});
    arguments.insert(arguments.end(), {L"-resize", down ? edge + L"x" : L"x" + edge, down ? L"-append" : L"+append", L"-quality", quality(to), studio.made.native()});
    if (auto drawn = run("imagemagick", arguments, context.stop); bad(drawn)) return finish(std::move(drawn));
    return finish(studio.keep(beside(context, suffix("joined"), L"." + utf8ToWide(to).value())));
}

ActionResult runImageTool(std::string_view id, const ActionContext& context, const Json& params) {
    if (id == "image.background") return removeBackground(context, params);
    if (id == "image.join") return joinImages(context, params);
    const auto input = extendedPath(std::filesystem::absolute(context.files.front()));
    const auto from = detectFormat(input);
    if (from.empty()) return toolFailed("error.convert.input");
    Studio studio(context.stop);
    if (auto opened = studio.open(input, from); bad(opened)) return finish(std::move(opened));
    if (id == "image.text") {
        if (auto drawn = studio.draw({}, "png"); bad(drawn)) return finish(std::move(drawn));
        std::ifstream file(studio.made, std::ios::binary);
        const std::string bytes{std::istreambuf_iterator<char>(file), {}};
        const auto read = ocr::recognize(std::as_bytes(std::span(bytes)), readingOptions(context.stop));
        if (!read.errorKey.empty()) return toolFailed(read.errorKey);
        if (read.text.empty()) return toolFailed("error.convert.picture_no_text");
        return finish(saveBytes(beside(context, L"", L".txt"), read.text));
    }
    constexpr std::string_view writable[] = {"png", "jpg", "webp", "bmp", "tiff", "gif", "avif", "jxl", "tga"};
    const std::string to = std::ranges::find(writable, from) != std::end(writable) ? from : "jpg";
    const auto extension = L"." + utf8ToWide(to).value_or(L"jpg");
    Arguments changes;
    std::string_view name;
    if (id == "image.resize") {
        auto size = utf8ToWide(params["size"].asString()).value_or(L"");
        if (size.empty() || size.find_first_not_of(L"0123456789%") != size.npos) return toolFailed("error.action.params");
        if (!size.ends_with(L'%')) size += L"x" + size + L">";
        changes = {L"-resize", size, L"-quality", quality(to)};
        name = "resized";
    } else if (id == "image.rotate") {
        const auto& turn = params["turn"].asString();
        if (turn == "mirror") changes = {L"-flop"};
        else if (turn == "90" || turn == "180" || turn == "270") changes = {L"-rotate", utf8ToWide(turn).value()};
        else return toolFailed("error.action.params");
        changes.insert(changes.end(), {L"-quality", quality(to)});
        name = "rotated";
    } else if (id == "image.crop") {
        const auto cut = parseCut(params["area"].asString());
        if (!cut) return toolFailed("error.convert.crop");
        if (cut->edges) changes = {L"-fuzz", L"4%", L"-trim", L"+repage"};
        else {
            const auto size = studio.size();
            if (size.width < 1 || size.height < 1) return toolFailed("error.convert.picture");
            int width = cut->width, height = cut->height;
            if (cut->ratio) {
                const double scale = std::min(double(size.width) / width, double(size.height) / height);
                width = std::max(1, static_cast<int>(width * scale + 0.5));
                height = std::max(1, static_cast<int>(height * scale + 0.5));
            }
            width = std::min(width, size.width);
            height = std::min(height, size.height);
            const int left = cut->left < 0 ? (size.width - width) / 2 : cut->left, top = cut->left < 0 ? (size.height - height) / 2 : cut->top;
            if (left >= size.width || top >= size.height) return toolFailed("error.convert.crop");
            changes = {L"-crop", std::to_wstring(width) + L"x" + std::to_wstring(height) + L"+" + std::to_wstring(left) + L"+" + std::to_wstring(top), L"+repage"};
        }
        changes.insert(changes.end(), {L"-quality", quality(to)});
        name = "cropped";
    } else if (id == "image.watermark") {
        const auto text = caption(params["text"].asString());
        const auto& place = params["place"].asString();
        if (text.find_first_not_of(L' ') == text.npos || (place != "corner" && place != "center")) return toolFailed("error.action.params");
        if (text.size() > 400) return toolFailed("error.convert.watermark_long");
        const auto font = fontFor(text);
        if (!font) return toolFailed("error.convert.watermark_font");
        const auto size = studio.size();
        const int edge = std::min(size.width, size.height);
        if (edge < 1) return toolFailed("error.convert.picture");
        const double wanted = edge * (place == "center" ? 0.12 : 0.05), fits = size.width * 0.9 / (0.62 * static_cast<double>(text.size()));
        const int points = std::max(6, static_cast<int>(std::min(wanted, fits)));
        const int margin = place == "center" ? 0 : std::max(2, edge / 40), shadow = std::max(1, points / 18);
        const auto alpha = std::to_wstring(std::clamp<std::int64_t>(params["opacity"].asInt(60), 5, 100) / 100.0).substr(0, 4);
        const auto offset = [&](int less) { return L"+" + std::to_wstring(std::max(0, margin - less)) + L"+" + std::to_wstring(std::max(0, margin - less)); };
        changes = {L"-font", *font, L"-pointsize", std::to_wstring(points), L"-density", L"72", L"-gravity", place == "center" ? L"center" : L"southeast",
            L"-fill", L"rgba(0,0,0," + alpha + L")", L"-annotate", place == "center" ? L"+" + std::to_wstring(shadow) + L"+" + std::to_wstring(shadow) : offset(shadow), text,
            L"-fill", L"rgba(255,255,255," + alpha + L")", L"-annotate", offset(0), text, L"-quality", quality(to)};
        if (studio.ask(L"%[colorspace]") == "CMYK") {
            const auto colors = studio.standardColors();
            changes.insert(changes.begin(), colors.begin(), colors.end());
        }
        const auto density = studio.ask(L"%xx%y %U");
        const auto gap = density.find(' ');
        const auto unit = gap == density.npos ? std::string() : density.substr(gap + 1);
        if ((unit == "PixelsPerInch" || unit == "PixelsPerCentimeter") && !density.starts_with("0x"))
            changes.insert(changes.end(), {L"-units", utf8ToWide(unit).value(), L"-density", utf8ToWide(density.substr(0, gap)).value()});
        name = "watermark";
    } else if (id == "image.clean") {
        changes = withoutMetadata;
        changes.insert(changes.end(), {L"-quality", quality(to)});
        name = "clean";
    } else if (id == "image.compress") {
        const auto level = std::clamp<std::int64_t>(params["quality"].asInt(75), 1, 100);
        changes = withoutMetadata;
        if (to == "png") changes.insert(changes.end(), {L"-colors", L"256", L"-define", L"png:compression-level=9"});
        else changes.insert(changes.end(), {L"-quality", std::to_wstring(level)});
        name = "compressed";
    } else {
        return toolFailed("error.action.unknown");
    }
    const bool frames = from == to && (from == "gif" || from == "webp" || from == "tiff");
    if (auto drawn = studio.draw(changes, to, frames); bad(drawn)) return finish(std::move(drawn));
    if (id == "image.crop" && parseCut(params["area"].asString())->edges) {
        const auto before = studio.size();
        studio.source = studio.made;
        const auto after = studio.size();
        if (after.width <= 1 && after.height <= 1 && before.width > 1) return toolFailed("error.convert.crop_blank");
    }
    std::error_code error;
    if (id == "image.compress" && std::filesystem::file_size(studio.made, error) >= std::filesystem::file_size(input, error))
        return toolFailed("error.convert.not_smaller");
    return finish(studio.keep(beside(context, suffix(name), extension)));
}

}
