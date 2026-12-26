#include "documents/convert.h"
#include "documents/docx_text.h"
#include "documents/odt_rtf.h"
#include "support.h"

#include <algorithm>
#include <stop_token>

namespace {

using namespace mt::documents;
using documents_test::Folder;

Document html(std::string_view text) {
    auto result = readHtml(text);
    MT_CHECK(result);
    return std::move(*result);
}

Document viaOdt(const Folder& folder, const Document& document) {
    const auto saved = writeOdt(document, folder / L"copy.odt");
    MT_CHECK(saved);
    auto result = readOdt(saved->output);
    MT_CHECK(result);
    return std::move(*result);
}

Document viaRtf(const Folder& folder, const Document& document) {
    const auto saved = writeRtf(document, folder / L"copy.rtf");
    MT_CHECK(saved);
    auto result = readRtf(saved->output);
    MT_CHECK(result);
    return std::move(*result);
}

Inline text(std::string value, bool bold = false) {
    Inline part;
    part.text = std::move(value);
    part.style.bold = bold;
    return part;
}

Inline mark(Inline::Kind kind, std::size_t index = 0) {
    Inline part;
    part.kind = kind;
    part.index = index;
    return part;
}

Block paragraph(std::vector<Inline> content) {
    Block block;
    block.content = std::move(content);
    return block;
}

const std::uint8_t pixel[]{0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A, 0x00, 0x00, 0x00, 0x0D, 0x49, 0x48, 0x44, 0x52, 0x00, 0x00, 0x00, 0x01,
    0x00, 0x00, 0x00, 0x01, 0x08, 0x06, 0x00, 0x00, 0x00, 0x1F, 0x15, 0xC4, 0x89, 0x00, 0x00, 0x00, 0x0D, 0x49, 0x44, 0x41, 0x54, 0x78, 0xDA, 0x63,
    0x64, 0x60, 0xF8, 0x5F, 0x0F, 0x00, 0x02, 0x87, 0x01, 0x80, 0xEB, 0x47, 0xBA, 0x92, 0x00, 0x00, 0x00, 0x00, 0x49, 0x45, 0x4E, 0x44, 0xAE, 0x42,
    0x60, 0x82};

Document rich() {
    Document document;
    document.title = "Заголовок файла";
    document.author = "Автор";
    document.pictures.push_back({"a.png", "image/png", mt::formats::Bytes(std::begin(pixel), std::end(pixel))});
    auto picture = mark(Inline::Kind::Image);
    picture.widthPt = 30;
    picture.heightPt = 20;
    Inline anchor = mark(Inline::Kind::Anchor);
    anchor.text = "place";
    document.blocks.push_back(paragraph({text("Текст  со  сноской"), mark(Inline::Kind::Note), anchor, picture}));
    document.notes.push_back({paragraph({text("Сноска")})});
    document.header.push_back(paragraph({text("Страница "), mark(Inline::Kind::PageNumber), text(" из "), mark(Inline::Kind::PageCount)}));
    return document;
}

void checkStructure(const Document& copy) {
    MT_CHECK(!copy.blocks.empty());
    MT_EQ(copy.blocks.front().kind, Block::Kind::Heading);
    MT_EQ(copy.blocks.front().level, 1);
    MT_EQ(plainText(copy.blocks.front().content), "Глава");
    const auto& line = copy.blocks.at(1).content;
    MT_EQ(plainText(line), "Обычный жирный курсив ссылка");
    MT_CHECK(std::ranges::any_of(line, [](const Inline& part) { return part.text == "жирный" && part.style.bold; }));
    MT_CHECK(std::ranges::any_of(line, [](const Inline& part) { return part.text == "курсив" && part.style.italic; }));
    MT_CHECK(std::ranges::any_of(line, [](const Inline& part) { return part.link == "https://example.com/a"; }));
    MT_EQ(std::ranges::count_if(copy.blocks, [](const Block& block) { return block.item.has_value(); }), 3);
    MT_CHECK(std::ranges::any_of(copy.blocks, [](const Block& block) { return block.item && block.item->level == 1 && !block.item->ordered; }));
    MT_CHECK(std::ranges::any_of(copy.blocks, [](const Block& block) { return block.item && block.item->ordered && block.item->number == 2; }));
    const auto table = std::ranges::find(copy.blocks, Block::Kind::Table, &Block::kind);
    MT_CHECK(table != copy.blocks.end());
    MT_EQ(table->rows.size(), std::size_t{2});
    MT_EQ(table->rows.front().cells.size(), std::size_t{1});
    MT_EQ(table->rows.front().cells.front().columns, 2);
    MT_EQ(table->rows.back().cells.size(), std::size_t{2});
    MT_EQ(plainText(table->rows.back().cells.back().blocks.at(0).content), "б");
}

constexpr std::string_view structure = "<h1>Глава</h1><p>Обычный <b>жирный</b> <i>курсив</i> <a href=\"https://example.com/a\">ссылка</a></p>"
    "<ol><li>один</li><li>два<ul><li>внутри</li></ul></li></ol><table><tr><td colspan=2>широкая</td></tr><tr><td>а</td><td>б</td></tr></table>";

void checkRich(const Document& copy, bool spaces) {
    MT_EQ(copy.title, "Заголовок файла");
    MT_EQ(copy.author, "Автор");
    MT_EQ(copy.notes.size(), std::size_t{1});
    MT_EQ(plainText(copy.notes.at(0).at(0).content), "Сноска");
    const auto& content = copy.blocks.at(0).content;
    if (spaces) MT_EQ(content.front().text, "Текст  со  сноской");
    MT_CHECK(std::ranges::any_of(content, [](const Inline& part) { return part.kind == Inline::Kind::Note && part.index == 0; }));
    MT_CHECK(std::ranges::any_of(content, [](const Inline& part) { return part.kind == Inline::Kind::Anchor && part.text == "place"; }));
    MT_CHECK(std::ranges::any_of(content, [](const Inline& part) { return part.kind == Inline::Kind::Image && part.widthPt > 29 && part.widthPt < 31; }));
    MT_EQ(copy.pictures.size(), std::size_t{1});
    MT_EQ(copy.pictures.front().type, "image/png");
    MT_CHECK(!copy.header.empty());
    const auto& header = copy.header.front().content;
    MT_CHECK(std::ranges::any_of(header, [](const Inline& part) { return part.kind == Inline::Kind::PageNumber; }));
    MT_CHECK(std::ranges::any_of(header, [](const Inline& part) { return part.kind == Inline::Kind::PageCount; }));
}

}

MT_TEST(odt_keeps_text_structure_and_styles) {
    const Folder folder;
    checkStructure(viaOdt(folder, html(structure)));
}

MT_TEST(rtf_keeps_text_structure_and_styles) {
    const Folder folder;
    checkStructure(viaRtf(folder, html(structure)));
}

MT_TEST(odt_keeps_notes_pictures_and_fields) {
    const Folder folder;
    checkRich(viaOdt(folder, rich()), true);
}

MT_TEST(rtf_keeps_notes_pictures_and_fields) {
    const Folder folder;
    checkRich(viaRtf(folder, rich()), true);
}

MT_TEST(rtf_reader_decodes_code_pages_and_unicode) {
    const Folder folder;
    documents_test::save(folder / L"a.rtf", "{\\rtf1\\ansi\\ansicpg1251\\deff0{\\fonttbl{\\f0\\fcharset204 Arial;}}{\\colortbl;\\red255\\green0\\blue0;}"
        "\\pard\\qc\\f0\\fs28 \\'cf\\'f0\\'e8\\'e2\\'e5\\'f2 {\\b\\cf1 \\u1052?\\u1080?\\u1088?}\\par"
        "{\\*\\unknown skipped}\\pard\\intbl a\\cell b\\cell\\row\\pard end\\par}");
    const auto document = readRtf(folder / L"a.rtf");
    MT_CHECK(document);
    MT_EQ(plainText(document->blocks.at(0).content), "Привет Мир");
    MT_EQ(document->blocks.at(0).align, Align::Center);
    const auto& bold = document->blocks.at(0).content.back();
    MT_CHECK(bold.style.bold && bold.style.color == 0xFF0000u && bold.style.sizePt == 14);
    MT_EQ(document->blocks.at(1).kind, Block::Kind::Table);
    MT_EQ(document->blocks.at(1).rows.at(0).cells.size(), std::size_t{2});
    MT_EQ(plainText(document->blocks.at(2).content), "end");
}

MT_TEST(odt_reader_reads_office_markup) {
    const Folder folder;
    const std::string content = "<?xml version=\"1.0\" encoding=\"UTF-8\"?><office:document-content "
        "xmlns:office=\"urn:oasis:names:tc:opendocument:xmlns:office:1.0\" xmlns:style=\"urn:oasis:names:tc:opendocument:xmlns:style:1.0\" "
        "xmlns:text=\"urn:oasis:names:tc:opendocument:xmlns:text:1.0\" xmlns:table=\"urn:oasis:names:tc:opendocument:xmlns:table:1.0\" "
        "xmlns:fo=\"urn:oasis:names:tc:opendocument:xmlns:xsl-fo-compatible:1.0\" xmlns:xlink=\"http://www.w3.org/1999/xlink\">"
        "<office:automatic-styles><style:style style:name=\"T1\" style:family=\"text\"><style:text-properties fo:font-weight=\"bold\" fo:color=\"#00ff00\"/></style:style>"
        "<style:style style:name=\"P1\" style:family=\"paragraph\"><style:paragraph-properties fo:text-align=\"end\" fo:margin-left=\"1in\"/></style:style>"
        "<text:list-style style:name=\"L1\"><text:list-level-style-number text:level=\"1\" style:num-suffix=\")\" style:num-format=\"a\" text:start-value=\"3\"/></text:list-style>"
        "</office:automatic-styles><office:body><office:text><text:h text:outline-level=\"2\">Раздел</text:h>"
        "<text:p text:style-name=\"P1\">a<text:s text:c=\"2\"/>b <text:span text:style-name=\"T1\">bold</text:span>\n   <text:a xlink:href=\"javascript:x\">bad</text:a></text:p>"
        "<text:list text:style-name=\"L1\"><text:list-item><text:p>first</text:p></text:list-item><text:list-item><text:p>second</text:p></text:list-item></text:list>"
        "<table:table><table:table-column table:number-columns-repeated=\"2\"/><table:table-row><table:table-cell table:number-columns-spanned=\"2\"><text:p>wide</text:p></table:table-cell>"
        "<table:covered-table-cell/></table:table-row><table:table-row><table:table-cell><text:p>x</text:p></table:table-cell><table:table-cell><text:p>y</text:p></table:table-cell></table:table-row></table:table>"
        "</office:text></office:body></office:document-content>";
    documents_test::writeZip(folder / L"a.odt", {{"mimetype", "application/vnd.oasis.opendocument.text"}, {"content.xml", content}});
    const auto document = readOdt(folder / L"a.odt");
    MT_CHECK(document);
    MT_EQ(document->blocks.at(0).level, 2);
    const auto& line = document->blocks.at(1);
    MT_EQ(plainText(line.content), "a  b bold bad");
    MT_EQ(line.align, Align::End);
    MT_EQ(line.leftPt, 72.0);
    MT_CHECK(std::ranges::any_of(line.content, [](const Inline& part) { return part.text == "bold" && part.style.bold && part.style.color == 0x00FF00u; }));
    MT_CHECK(std::ranges::none_of(line.content, [](const Inline& part) { return !part.link.empty(); }));
    MT_EQ(document->blocks.at(2).item->marker, "c)");
    MT_EQ(document->blocks.at(3).item->marker, "d)");
    MT_EQ(document->blocks.at(4).rows.at(0).cells.size(), std::size_t{1});
    MT_EQ(document->blocks.at(4).rows.at(0).cells.at(0).columns, 2);
}

MT_TEST(odt_and_rtf_reject_broken_input_and_stop) {
    const Folder folder;
    documents_test::save(folder / L"bad.rtf", "not rtf");
    MT_CHECK(!readRtf(folder / L"bad.rtf"));
    documents_test::writeZip(folder / L"bad.odt", {{"mimetype", "application/vnd.oasis.opendocument.spreadsheet"}, {"content.xml", "<x/>"}});
    MT_CHECK(!readOdt(folder / L"bad.odt"));
    std::stop_source source;
    source.request_stop();
    ConvertOptions options;
    options.stop = source.get_token();
    const auto stopped = writeOdt(rich(), folder / L"stop.odt", options);
    MT_CHECK(!stopped && stopped.cancelled());
    const auto stoppedRtf = writeRtf(rich(), folder / L"stop.rtf", options);
    MT_CHECK(!stoppedRtf && stoppedRtf.cancelled());
}

MT_TEST(documents_convert_between_odt_and_rtf) {
    const Folder folder;
    MT_CHECK(writeOdt(html(structure), folder / L"start.odt"));
    const auto rtf = convertDocument(folder / L"start.odt", folder / L"middle.rtf");
    MT_CHECK(rtf);
    const auto odt = convertDocument(folder / L"middle.rtf", folder / L"end.odt");
    MT_CHECK(odt);
    const auto copy = readDocument(folder / L"end.odt");
    MT_CHECK(copy);
    checkStructure(*copy);
}
