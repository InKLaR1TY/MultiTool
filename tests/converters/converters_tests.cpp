#include "convert/tools.h"
#include "engines/engine_run.h"
#include "engines/engines.h"
#include "pdf/pdf.h"
#include "converters/converters.h"
#include "documents/support.h"
#include "convert/formats.h"
#include "sheets/sheets.h"
#include "convert/engine.h"
#include "screen/image.h"
#include "shared/paths.h"
#include "shared/strings.h"

#include <fstream>
#include <iostream>
#include <map>

namespace {

using documents_test::Folder;
using documents_test::readFile;

void save(const std::filesystem::path& file, std::string_view text) {
    std::ofstream(file, std::ios::binary) << text;
}

void word(const std::filesystem::path& file) {
    documents_test::writeZip(file, {
        {"[Content_Types].xml", "<Types xmlns=\"http://schemas.openxmlformats.org/package/2006/content-types\"><Default Extension=\"xml\" ContentType=\"application/xml\"/>"
            "<Default Extension=\"rels\" ContentType=\"application/vnd.openxmlformats-package.relationships+xml\"/>"
            "<Override PartName=\"/word/document.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.wordprocessingml.document.main+xml\"/></Types>"},
        {"_rels/.rels", "<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\"><Relationship Id=\"r\" "
            "Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/officeDocument\" Target=\"word/document.xml\"/></Relationships>"},
        {"word/document.xml", "<w:document xmlns:w=\"http://schemas.openxmlformats.org/wordprocessingml/2006/main\"><w:body><w:p><w:r><w:t>Привет, мир</w:t></w:r></w:p></w:body></w:document>"}});
}

const std::map<std::string_view, std::string> samples{
    {"txt", "Привет\r\n\r\nмир"}, {"md", "# Привет\n\n- один\n- два\n"}, {"html", "<h1>Привет</h1><table><tr><td>мир</td></tr></table>"},
    {"rtf", "{\\rtf1\\ansi\\ansicpg1251\\deff0{\\fonttbl{\\f0 Arial;}}\\f0 Hello world\\par}"},
    {"csv", "id;name\r\n01;Иван\r\n"}, {"tsv", "id\tname\r\n01\tИван\r\n"},
    {"json", R"([{"id":"01","name":"Иван"}])"}, {"yaml", "name: Иван\nid: 1\n"}, {"toml", "name = \"Иван\"\n"},
    {"ini", "[a]\nname=Иван\n"}, {"xml", "<a><name>Иван</name></a>"},
    {"srt", "1\r\n00:00:01,000 --> 00:00:02,000\r\nПривет\r\n"}, {"vtt", "WEBVTT\n\n00:01.000 --> 00:02.000\nПривет\n"},
    {"sbv", "0:00:01.000,0:00:02.000\nПривет\n"},
    {"ass", "[Script Info]\nScriptType: v4.00+\n\n[Events]\nFormat: Layer, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text\n"
        "Dialogue: 0,0:00:01.00,0:00:02.00,Default,,0,0,0,,Привет\n"},
    {"obj", "mtllib colors.mtl\nv 0 0 0\nv 1 0 0\nv 0 1 0\nusemtl red\nf 1 2 3\n"},
    {"stl", "solid a\nfacet normal 0 0 1\nouter loop\nvertex 0 0 0\nvertex 1 0 0\nvertex 0 1 0\nendloop\nendfacet\nendsolid a\n"},
    {"ply", "ply\nformat ascii 1.0\nelement vertex 3\nproperty float x\nproperty float y\nproperty float z\nelement face 1\nproperty list uchar int vertex_indices\nend_header\n0 0 0\n1 0 0\n0 1 0\n3 0 1 2\n"}};

}

MT_TEST(converters_every_own_route_works) {
    mt::converters::install();
    const Folder folder;
    save(folder / L"colors.mtl", "newmtl red\nKd 1 0 0\n");
    word(folder / L"Отчёт.docx");
    word(folder / L"Отчёт.docm");
    word(folder / L"Отчёт.dotx");
    for (const auto& [id, text] : samples) save((folder / L"Отчёт.").native() + std::wstring(id.begin(), id.end()), text);
    for (const auto* id : {"glb", "gltf", "3mf"}) {
        const auto made = mt::convertFile(folder / L"Отчёт.stl", id, {});
        MT_EQ(made.errorKey, "");
    }
    for (const auto* id : {"xlsx", "ods", "sqlite"}) MT_EQ(mt::convertFile(folder / L"Отчёт.csv", id, {}).errorKey, "");
    std::filesystem::copy_file(folder / L"Отчёт.xlsx", folder / L"Отчёт.xlsm");
    for (const auto* id : {"epub", "fb2", "odt"}) {
        const auto made = mt::convertFile(folder / L"Отчёт.docx", id, {});
        MT_EQ(made.errorKey, "");
    }
    std::filesystem::copy_file(L"C:\\Windows\\Fonts\\arial.ttf", folder / L"Отчёт.ttf");
    MT_EQ(mt::convertFile(folder / L"Отчёт.ttf", "woff", {}).errorKey, "");
    mt::ActionContext packing;
    packing.kind = mt::ContextKind::Files;
    packing.files = {(folder / L"Отчёт.txt").native(), (folder / L"Отчёт.md").native()};
    mt::ActionRegistry tools;
    mt::registerTools(tools);
    for (const auto* id : {"zip", "7z", "tar", "tgz", "txz", "tbz2", "tzst"}) {
        const auto packed = tools.run("archive.create", packing, mt::Json::Object{{"format", id}});
        MT_EQ(packed.errorKey, "");
        std::filesystem::rename(packed.outputs.front(), (folder / L"Отчёт.").native() + std::wstring(id, id + std::char_traits<char>::length(id)));
    }
    std::size_t routes = 0;
    for (const auto& from : mt::convert::allFormats()) {
        if (mt::convert::isMedia(from) || from.media == mt::convert::Media::Picture) continue;
        if (from.id == "doc" || from.id.starts_with("pp") || from.id == "odp" || from.id == "pdf" || from.id == "otf" || from.id == "rar" || from.id == "iso") continue;
        const std::filesystem::path source = (folder / L"Отчёт.").native() + std::wstring(from.id.begin(), from.id.end());
        for (const auto& to : mt::convert::allFormats()) {
            if (!mt::convert::hasRoute(from, to) || (from.id == "woff" && to.id == "otf")) continue;
            ++routes;
            MT_EQ(mt::detectFormat(source), from.id);
            const auto result = mt::convertFile(source, to.id, {});
            if (!result.errorKey.empty()) std::cerr << from.id << " to " << to.id << ": " << result.errorKey << '\n';
            MT_EQ(result.errorKey, "");
            MT_EQ(mt::detectFormat(result.output), to.id);
            MT_CHECK(result.output != source);
        }
    }
    MT_CHECK(routes > 100);
}

MT_TEST(converters_keep_text_names_and_existing_files) {
    mt::converters::install();
    const Folder folder;
    word(folder / L"план.docx");
    MT_CHECK(mt::targetsFor({(folder / L"план.docx").native()}) == (std::vector<std::string>{"pdf", "html", "md", "txt", "epub", "fb2", "odt", "rtf"}));
    save(folder / L"план.txt", "мой текст");
    const auto text = mt::convertFile(folder / L"план.docx", "txt", {});
    MT_EQ(text.errorKey, "");
    MT_CHECK(text.output.filename() != L"план.txt");
    MT_EQ(readFile(folder / L"план.txt"), "мой текст");
    MT_CHECK(readFile(text.output).find("Привет, мир") != std::string::npos);
    save(folder / L"таблица.csv", "код,имя\r\n007,\"А, Б\"\r\n");
    const auto json = mt::convertFile(folder / L"таблица.csv", "json", {});
    MT_CHECK(readFile(json.output).find("\"007\"") != std::string::npos);
}

MT_TEST(converters_report_bad_input) {
    mt::converters::install();
    const Folder folder;
    save(folder / L"битый.docx", "PK\x03\x04 не архив");
    MT_CHECK(!mt::convertFile(folder / L"битый.docx", "pdf", {}).errorKey.empty());
    save(folder / L"картинка.docx", "\x89PNG\r\n\x1a\n");
    MT_EQ(mt::detectFormat(folder / L"картинка.docx"), "png");
    save(folder / L"а.json", "{");
    const auto broken = mt::convertFile(folder / L"а.json", "yaml", {});
    MT_EQ(broken.errorKey, "error.data.syntax");
    MT_CHECK(!std::filesystem::exists(folder / L"а.yaml"));
}

MT_TEST(converters_split_a_workbook_into_sheets) {
    mt::converters::install();
    const Folder folder;
    mt::sheets::Workbook book(3);
    book[0].name = "Доходы";
    book[0].rows = {{"код", "сумма"}, {"007", "12.5"}};
    book[1].name = "Расходы";
    book[1].rows = {{"код"}, {"8"}};
    book[2].name = "Скрытый";
    book[2].rows = {{"секрет"}};
    book[2].visibility = mt::sheets::Visibility::Hidden;
    MT_CHECK(mt::sheets::writeWorkbook(mt::sheets::Format::Xlsx, folder / L"книга.xlsx", book));
    const auto csv = mt::convertFile(folder / L"книга.xlsx", "csv", {});
    MT_EQ(csv.errorKey, "");
    MT_CHECK(csv.output.filename() == L"книга - Доходы.csv");
    MT_CHECK(std::filesystem::exists(folder / L"книга - Расходы.csv"));
    MT_CHECK(!std::filesystem::exists(folder / L"книга - Скрытый.csv"));
    MT_CHECK(readFile(csv.output).find("007") != std::string::npos);
    const auto json = readFile(mt::convertFile(folder / L"книга.xlsx", "json", {}).output);
    MT_CHECK(json.find("Доходы") != std::string::npos && json.find("секрет") == std::string::npos);
    MT_EQ(mt::convertFile(folder / L"книга.xlsx", "pdf", {}).errorKey, "");
}

MT_TEST(converters_name_repeated_and_empty_columns) {
    mt::converters::install();
    const Folder folder;
    save(folder / L"a.csv", "x,x,\r\n1,2,3\r\n");
    const auto json = mt::convertFile(folder / L"a.csv", "json", {});
    MT_EQ(json.errorKey, "");
    const auto text = readFile(json.output);
    MT_CHECK(text.find("\"x\"") != std::string::npos && text.find("\"x (2)\"") != std::string::npos && text.find("\"column 3\"") != std::string::npos);
}

MT_TEST(archive_tools_pack_lock_check_and_extract) {
    mt::converters::install();
    const Folder folder;
    std::filesystem::create_directory(folder / L"папка [1]");
    save(folder / L"папка [1]/а.txt", "раз");
    save(folder / L"папка [1]/б.txt", "два");
    mt::ActionRegistry tools;
    mt::registerTools(tools);
    mt::ActionContext context;
    context.kind = mt::ContextKind::Files;
    context.files = {(folder / L"папка [1]").native()};
    const auto made = tools.run("archive.create", context, {});
    MT_EQ(made.errorKey, "");
    MT_CHECK(made.outputs.front().filename() == L"папка [1].zip");
    const auto second = tools.run("archive.create", context, {});
    MT_CHECK(second.outputs.front() != made.outputs.front());
    context.files = {made.outputs.front().native()};
    MT_CHECK(tools.run("archive.test", context, {}).ok);
    const auto extracted = tools.run("archive.extract", context, {});
    MT_EQ(extracted.errorKey, "");
    MT_CHECK(extracted.outputs.front() != folder / L"папка [1]");
    MT_EQ(readFile(extracted.outputs.front() / L"б.txt"), "два");
    save(folder / L"плохой.zip", "PK\x03\x04 мусор");
    context.files = {(folder / L"плохой.zip").native()};
    MT_CHECK(!tools.run("archive.extract", context, {}).ok);
    std::size_t hidden = 0;
    for (const auto& item : std::filesystem::directory_iterator(folder / L".")) hidden += item.path().filename().native().starts_with(L".multitool");
    MT_EQ(hidden, 0U);
}

MT_TEST(pdf_and_picture_routes_with_engines) {
    mt::converters::install();
    if (mt::availableEngines({"pdfium", "qpdf", "imagemagick", "resvg"}).size() != 4) {
        std::cerr << "skipped: engines\n";
        return;
    }
    const Folder folder;
    save(folder / L"рисунок [1].svg", "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"60\" height=\"40\"><rect width=\"60\" height=\"40\" fill=\"red\"/></svg>");
    const auto drawn = mt::convertFile(folder / L"рисунок [1].svg", "png", {});
    MT_EQ(drawn.errorKey, "");
    for (const auto* id : {"jpg", "webp", "bmp", "tiff", "gif", "ico", "avif", "jxl", "tga", "pdf"}) {
        const auto made = mt::convertFile(folder / L"рисунок [1].svg", id, {});
        MT_EQ(made.errorKey, "");
        MT_EQ(mt::detectFormat(made.output), id);
    }
    MT_EQ(mt::convertFile(drawn.output, "pdf", {}).errorKey, "");
    const auto magick = mt::findEngine("imagemagick").path;
    const auto draw = [&](std::vector<std::wstring> arguments, const wchar_t* name) {
        arguments.push_back((folder / name).native());
        MT_EQ(mt::runEngine(magick, arguments, {}, std::chrono::seconds(30), {}).exitCode, 0UL);
        return folder / name;
    };
    const auto scans = draw({L"-size", L"50x70", L"xc:red", L"xc:green", L"xc:blue"}, L"скан.tiff");
    const auto pagesOf = [](const std::filesystem::path& file) {
        return mt::pdf::info({mt::findEngine("pdfium").path, {}}, {file, {}}, {}).value.pages;
    };
    MT_EQ(pagesOf(mt::convertFile(scans, "pdf", {}).output).size(), 3U);
    const auto photo = draw({L"-size", L"80x40", L"xc:red"}, L"фото.jpg");
    auto turned = readFile(photo);
    turned.insert(2, std::string("\xFF\xE1\x00\x22" "Exif\0\0" "MM\x00\x2A\x00\x00\x00\x08\x00\x01\x01\x12\x00\x03\x00\x00\x00\x01\x00\x06\x00\x00\x00\x00\x00\x00", 36));
    save(photo, turned);
    const auto upright = pagesOf(mt::convertFile(photo, "pdf", {}).output);
    MT_EQ(upright.size(), 1U);
    MT_CHECK(upright.front().height > upright.front().width);
    save(folder / L"письмо.txt", "Первая строка\r\n\r\nВторая строка");
    const auto book = mt::convertFile(folder / L"письмо.txt", "pdf", {});
    MT_EQ(book.errorKey, "");
    const auto text = mt::convertFile(book.output, "txt", {});
    MT_EQ(text.errorKey, "");
    MT_CHECK(readFile(text.output).find("Вторая строка") != std::string::npos);
    for (const auto* id : {"docx", "html", "md", "png", "jpg"}) MT_EQ(mt::convertFile(book.output, id, {}).errorKey, "");

    mt::ActionRegistry tools;
    mt::registerTools(tools);
    mt::ActionContext context;
    context.kind = mt::ContextKind::Files;
    context.files = {book.output.native(), book.output.native()};
    const auto merged = tools.run("pdf.merge", context, {});
    MT_EQ(merged.errorKey, "");
    context.files = {merged.outputs.front().native()};
    const auto pages = tools.run("pdf.split", context, {});
    MT_EQ(pages.outputs.size(), 2U);
    MT_EQ(tools.run("pdf.extract", context, mt::Json::Object{{"pages", "2"}}).errorKey, "");
    MT_EQ(tools.run("pdf.extract", context, mt::Json::Object{{"pages", "3-"}}).errorKey, "error.pdf.range");
    MT_EQ(tools.run("pdf.watermark", context, mt::Json::Object{{"text", "Черновик"}}).errorKey, "");
    for (const auto* id : {"pdf.rotate", "pdf.number", "pdf.compress", "pdf.repair"}) MT_EQ(tools.run(id, context, {}).errorKey, "");
    const auto closed = tools.run("pdf.protect", context, mt::Json::Object{{"password", "Пароль1"}});
    MT_EQ(closed.errorKey, "");
    context.files = {closed.outputs.front().native()};
    MT_CHECK(!tools.run("pdf.unprotect", context, mt::Json::Object{{"password", "нет"}}).ok);
    MT_EQ(tools.run("pdf.unprotect", context, mt::Json::Object{{"password", "Пароль1"}}).errorKey, "");
    context.files = {drawn.output.native()};
    for (const auto* id : {"image.resize", "image.rotate", "image.clean"}) MT_EQ(tools.run(id, context, {}).errorKey, "");
}

MT_TEST(abandoned_folders_are_removed_when_their_owner_is_gone) {
    const Folder folder;
    const auto left = folder / L".multitool-0000";
    const auto foreign = folder / L"документы";
    for (const auto& path : {left, foreign}) {
        std::filesystem::create_directory(path);
        save(path / L"а.txt", "x");
    }
    const auto markers = mt::localDataDir() / L"converting";
    MT_CHECK(mt::writeFileAtomic(markers / L"4294967292-1", mt::wideToUtf8(left.native()).value()));
    MT_CHECK(mt::writeFileAtomic(markers / L"4294967292-2", mt::wideToUtf8(foreign.native()).value()));
    mt::TempMarker own(folder / L".multitool-1111");
    mt::removeAbandonedTempFiles();
    own.release();
    MT_CHECK(!std::filesystem::exists(left));
    MT_CHECK(std::filesystem::exists(foreign / L"а.txt"));
}

MT_TEST(web_page_keeps_local_pictures_and_drops_active_content) {
    const Folder folder;
    save(folder / L"точка.svg", "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"9\" height=\"9\"/>");
    save(folder / L"страница.html", "<p>Текст <img src=\"точка.svg\"></p><math><mi>x</mi><mtext onclick=\"alert(1)\">y</mtext></math>");
    const auto page = mt::convertFile(mt::extendedPath(folder / L"страница.html"), "odt", {});
    MT_EQ(page.errorKey, "");
    MT_EQ(page.warningKey, "");
    save(folder / L"заметка.md", "<math><mtext><script>alert(1)</script></mtext></math>\n\n- a\n  - b\n");
    const auto note = mt::convertFile(folder / L"заметка.md", "html", {});
    MT_EQ(note.errorKey, "");
    MT_CHECK(readFile(note.output).find("alert") == std::string::npos);
    save(folder / L"лишняя.rtf", "{\\rtf1\\intbl a\\cell}}");
    MT_EQ(mt::convertFile(folder / L"лишняя.rtf", "txt", {}).errorKey, "");
}

MT_TEST(pictures_are_cropped_signed_and_joined) {
    mt::converters::install();
    if (mt::availableEngines({"imagemagick", "resvg"}).size() != 2) {
        std::cout << "SKIP engine packs are not installed\n";
        return;
    }
    const Folder folder;
    mt::ActionRegistry tools;
    mt::registerTools(tools);
    save(folder / L"рисунок.svg", "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"400\" height=\"300\"><rect width=\"400\" height=\"300\" fill=\"#fff\"/><rect x=\"100\" y=\"50\" width=\"200\" height=\"100\" fill=\"#204080\"/></svg>");
    const auto picture = mt::convertFile(folder / L"рисунок.svg", "png", {});
    MT_EQ(picture.errorKey, "");
    mt::ActionContext context;
    context.kind = mt::ContextKind::Files;
    context.files = {picture.output.native()};
    const auto shape = [](const std::filesystem::path& path) {
        const auto image = mt::screen::load(path);
        return image ? std::pair(image->width, image->height) : std::pair(0, 0);
    };
    const auto crop = [&](const char* area) { return tools.run("image.crop", context, mt::Json::Object{{"area", area}}); };
    MT_CHECK(shape(crop("1:1").outputs.at(0)) == std::pair(300, 300));
    MT_CHECK(shape(crop("200 х 100").outputs.at(0)) == std::pair(200, 100));
    MT_CHECK(shape(crop("поля").outputs.at(0)) == std::pair(200, 100));
    MT_CHECK(shape(crop("50x40+390+0").outputs.at(0)) == std::pair(10, 40));
    for (const auto* wrong : {"", "16", "0:9", "10x", "10x10+5", "10x10+500+0", "abc"}) MT_CHECK(!crop(wrong).ok);
    for (const auto* place : {"corner", "center"}) {
        const auto signedOne = tools.run("image.watermark", context, mt::Json::Object{{"text", "@100% \\n Иван"}, {"place", place}});
        MT_EQ(signedOne.errorKey, "");
        MT_CHECK(mt::screen::load(signedOne.outputs.at(0))->pixels != mt::screen::load(picture.output)->pixels);
    }
    const auto turned = tools.run("image.rotate", context, {});
    context.files = {picture.output.native(), turned.outputs.at(0).native()};
    MT_CHECK(shape(tools.run("image.join", context, {}).outputs.at(0)) == std::pair(300, 625));
    MT_CHECK(shape(tools.run("image.join", context, mt::Json::Object{{"side", "right"}}).outputs.at(0)) == std::pair(625, 300));
}

MT_TEST(videos_are_turned_joined_and_get_subtitles) {
    mt::converters::install();
    const Folder folder;
    const auto ffmpeg = mt::findFfmpeg({});
    if (ffmpeg.empty()) return;
    const auto make = [&](const wchar_t* name, std::vector<std::wstring> arguments) {
        arguments.insert(arguments.begin(), {L"-hide_banner", L"-y", L"-v", L"error"});
        arguments.push_back((folder / name).native());
        MT_EQ(mt::runEngine(ffmpeg, arguments, {}, std::chrono::minutes(1), {}).exitCode, 0u);
    };
    make(L"раз.mp4", {L"-f", L"lavfi", L"-i", L"testsrc=size=320x240:rate=25:duration=2", L"-f", L"lavfi", L"-i", L"sine=duration=2", L"-pix_fmt", L"yuv420p", L"-shortest"});
    make(L"два's.mkv", {L"-f", L"lavfi", L"-i", L"testsrc=size=200x300:rate=10:duration=1", L"-pix_fmt", L"yuv420p"});
    const auto look = [&](const std::filesystem::path& path) {
        std::string text;
        mt::runEngine(ffmpeg, {L"-hide_banner", L"-i", path.native()}, {}, std::chrono::minutes(1), [&](std::string_view line) { text += std::string(line) + "\n"; });
        return text;
    };
    mt::ActionRegistry tools;
    mt::registerTools(tools);
    mt::ActionContext context;
    context.kind = mt::ContextKind::Files;
    context.files = {(folder / L"раз.mp4").native()};
    const auto turned = tools.run("video.rotate", context, {});
    MT_EQ(turned.errorKey, "");
    MT_CHECK(look(turned.outputs.at(0)).find("240x320") != std::string::npos);
    MT_EQ(tools.run("video.subtitles", context, {}).errorKey, "error.convert.subtitles_missing");
    context.files.push_back((folder / L"два's.mkv").native());
    const auto joined = tools.run("video.join", context, {});
    MT_EQ(joined.errorKey, "");
    const auto told = look(joined.outputs.at(0));
    MT_CHECK(told.find("320x240") != std::string::npos && told.find("Duration: 00:00:03") != std::string::npos && told.find("Audio: aac") != std::string::npos);
    MT_EQ(tools.run("video.subtitles", context, {}).errorKey, "error.convert.subtitles_pair");
    save(folder / L"раз.ru.srt", "1\r\n00:00:00,000 --> 00:00:02,000\r\n\xCF\xF0\xE8\xE2\xE5\xF2, \xEA\xE0\xEA \xE4\xE5\xEB\xE0\r\n");
    save(folder / L"два's.vtt", "WEBVTT\n\n00:00.000 --> 00:01.000\nHello\n");
    context.files.pop_back();
    for (const auto* way : {"track", "burn"}) for (const auto* name : {L"раз.mp4", L"два's.mkv"}) {
        context.files = {(folder / name).native()};
        const auto done = tools.run("video.subtitles", context, mt::Json::Object{{"way", way}});
        MT_EQ(done.errorKey + done.errorDetail, "");
        MT_EQ(look(done.outputs.at(0)).find("Subtitle: ") != std::string::npos, std::string_view(way) == "track");
    }
}
