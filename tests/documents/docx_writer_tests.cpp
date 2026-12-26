#include "documents/convert.h"
#include "documents/docx_text.h"
#include "support.h"

namespace {

using namespace mt::documents;
using documents_test::Folder;

Document again(const Folder& folder, const Document& document) {
    const auto saved = writeDocx(document, folder / L"new.docx");
    MT_CHECK(saved);
    auto result = readDocx(saved->output);
    MT_CHECK(result);
    return std::move(*result);
}

Document html(std::string_view text) {
    auto result = readHtml(text);
    MT_CHECK(result);
    return std::move(*result);
}

}

MT_TEST(docx_writer_keeps_text_structure_and_styles) {
    const Folder folder;
    const auto source = html("<h1>Глава</h1><p>Обычный <b>жирный</b> <i>курсив</i> <a href=\"https://example.com/a\">ссылка</a></p>"
        "<ol><li>один</li><li>два<ul><li>внутри</li></ul></li></ol><table><tr><td colspan=2>широкая</td></tr><tr><td>а</td><td>б</td></tr></table>");
    const auto copy = again(folder, source);
    MT_EQ(copy.blocks.front().level, 1);
    MT_EQ(plainText(copy.blocks.front().content), "Глава");
    const auto& paragraph = copy.blocks.at(1).content;
    MT_EQ(plainText(paragraph), "Обычный жирный курсив ссылка");
    MT_CHECK(std::ranges::any_of(paragraph, [](const Inline& part) { return part.text == "жирный" && part.style.bold; }));
    MT_CHECK(std::ranges::any_of(paragraph, [](const Inline& part) { return part.text == "курсив" && part.style.italic; }));
    MT_CHECK(std::ranges::any_of(paragraph, [](const Inline& part) { return part.link == "https://example.com/a"; }));
    MT_EQ(std::ranges::count_if(copy.blocks, [](const Block& block) { return block.item.has_value(); }), 3);
    const auto table = std::ranges::find(copy.blocks, Block::Kind::Table, &Block::kind);
    MT_CHECK(table != copy.blocks.end());
    MT_EQ(table->rows.size(), std::size_t{2});
    MT_EQ(table->rows.front().cells.size(), std::size_t{1});
}

MT_TEST(html_reader_opens_nothing_outside) {
    const auto document = html("<p>a<script>alert(1)</script><img src=\"https://example.com/x.png\"><img src=\"../../secret.png\"><img src=\"file:///C:/x.png\"></p>");
    MT_CHECK(document.pictures.empty());
    MT_CHECK(!document.notices.empty());
    MT_CHECK(plainText(document.blocks.at(0).content).find("alert") == std::string::npos);
}

MT_TEST(text_reader_finds_the_encoding) {
    const Folder folder;
    documents_test::save(folder / L"a.txt", "\xCF\xF0\xE8\xE2\xE5\xF2, \xFD\xF2\xEE \xEE\xE1\xFB\xF7\xED\xFB\xE9 \xF2\xE5\xEA\xF1\xF2\r\n");
    const auto document = readText(folder / L"a.txt");
    MT_CHECK(document);
    MT_EQ(plainText(document->blocks.at(0).content), "Привет, это обычный текст");
}
