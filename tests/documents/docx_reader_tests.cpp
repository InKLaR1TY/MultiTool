#include "documents/convert.h"
#include "documents/read.h"
#include "documents/write.h"

#include "support.h"

using namespace mt::documents;
using documents_test::Folder;

namespace {

constexpr std::string_view spaces = " xmlns:w=\"http://schemas.openxmlformats.org/wordprocessingml/2006/main\""
    " xmlns:r=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships\" xmlns:m=\"http://schemas.openxmlformats.org/officeDocument/2006/math\""
    " xmlns:a=\"http://schemas.openxmlformats.org/drawingml/2006/main\" xmlns:wp=\"http://schemas.openxmlformats.org/drawingml/2006/wordprocessingDrawing\"";

std::string relationship(std::string_view id, std::string_view type, std::string_view target, bool external = false) {
    return "<Relationship Id=\"" + std::string(id) + "\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/" + std::string(type) +
        "\" Target=\"" + std::string(target) + "\"" + (external ? " TargetMode=\"External\"" : "") + "/>";
}

std::string paragraph(std::string_view text, std::string_view properties = {}) {
    return "<w:p><w:pPr>" + std::string(properties) + "</w:pPr><w:r><w:t xml:space=\"preserve\">" + std::string(text) + "</w:t></w:r></w:p>";
}

struct Sample {
    std::string body, links, styles, numbering;
    std::vector<std::pair<std::string, std::string>> more;
};

Document read(const Folder& folder, const Sample& sample) {
    const std::string open = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>";
    std::vector<std::pair<std::string, std::string>> parts{
        {"_rels/.rels", open + "<Relationships>" + relationship("r1", "officeDocument", "word/document.xml") + "</Relationships>"},
        {"word/document.xml", open + "<w:document" + std::string(spaces) + "><w:body>" + sample.body + "</w:body></w:document>"},
        {"word/_rels/document.xml.rels", open + "<Relationships>" + relationship("s", "styles", "styles.xml") + relationship("n", "numbering", "numbering.xml") +
            relationship("f", "footnotes", "footnotes.xml") + sample.links + "</Relationships>"},
        {"word/styles.xml", open + "<w:styles" + std::string(spaces) + ">" + sample.styles + "</w:styles>"},
        {"word/numbering.xml", open + "<w:numbering" + std::string(spaces) + ">" + sample.numbering + "</w:numbering>"}};
    for (const auto& part : sample.more) parts.push_back(part);
    documents_test::writeZip(folder / L"a.docx", parts);
    auto document = readDocx(folder / L"a.docx");
    MT_CHECK(document);
    return std::move(*document);
}

std::string level(int at, std::string_view format, std::string_view text) {
    return std::format("<w:lvl w:ilvl=\"{}\"><w:start w:val=\"1\"/><w:numFmt w:val=\"{}\"/><w:lvlText w:val=\"{}\"/></w:lvl>", at, format, text);
}

std::string item(int list, int at, std::string_view text) {
    return paragraph(text, std::format("<w:numPr><w:ilvl w:val=\"{}\"/><w:numId w:val=\"{}\"/></w:numPr>", at, list));
}

}

MT_TEST(styles_defaults_and_direct_formatting_are_combined) {
    const Folder folder;
    Sample sample;
    sample.styles = "<w:docDefaults><w:rPrDefault><w:rPr><w:rFonts w:ascii=\"Arial\"/><w:sz w:val=\"24\"/></w:rPr></w:rPrDefault></w:docDefaults>"
        "<w:style w:type=\"paragraph\" w:styleId=\"base\"><w:name w:val=\"base\"/><w:pPr><w:spacing w:after=\"200\"/></w:pPr><w:rPr><w:b/></w:rPr></w:style>"
        "<w:style w:type=\"paragraph\" w:styleId=\"h\"><w:name w:val=\"heading 2\"/><w:basedOn w:val=\"base\"/><w:rPr><w:color w:val=\"FF0000\"/></w:rPr></w:style>"
        "<w:style w:type=\"paragraph\" w:styleId=\"loop\"><w:basedOn w:val=\"loop\"/></w:style>";
    sample.body = "<w:p><w:pPr><w:pStyle w:val=\"h\"/><w:jc w:val=\"center\"/></w:pPr><w:r><w:rPr><w:b w:val=\"0\"/><w:i/></w:rPr><w:t>Глава</w:t></w:r></w:p>" +
        paragraph("x", "<w:pStyle w:val=\"loop\"/>");
    const auto document = read(folder, sample);
    const auto& block = document.blocks.at(0);
    MT_CHECK(block.kind == Block::Kind::Heading && block.level == 2 && block.align == Align::Center);
    MT_EQ(block.afterPt, 10.0);
    const auto& style = block.content.at(0).style;
    MT_CHECK(!style.bold && style.italic && style.font == "Arial" && style.sizePt == 12 && style.color == 0xFF0000u);
    MT_EQ(document.blocks.size(), std::size_t{2});
}

MT_TEST(list_numbers_follow_levels_restarts_and_letters) {
    const Folder folder;
    Sample sample;
    sample.numbering = "<w:abstractNum w:abstractNumId=\"0\">" + level(0, "decimal", "%1.") + level(1, "decimal", "%1.%2.") + level(2, "russianLower", "%3)") + "</w:abstractNum>"
        "<w:num w:numId=\"1\"><w:abstractNumId w:val=\"0\"/></w:num>"
        "<w:num w:numId=\"2\"><w:abstractNumId w:val=\"0\"/><w:lvlOverride w:ilvl=\"0\"><w:startOverride w:val=\"5\"/></w:lvlOverride></w:num>";
    sample.body = item(1, 0, "a") + item(1, 1, "b") + item(1, 1, "c") + item(1, 2, "d") + item(1, 2, "e") + item(1, 0, "f") + item(1, 1, "g") + item(2, 0, "h") + item(2, 0, "i");
    const auto document = read(folder, sample);
    std::vector<std::string> markers;
    for (const auto& block : document.blocks) markers.push_back(block.item ? block.item->marker : "");
    MT_CHECK(markers == std::vector<std::string>{"1.", "1.1.", "1.2.", "а)", "б)", "2.", "2.1.", "5.", "6."});
    const auto html = semanticHtml(document, {});
    MT_CHECK(html.find("<ol><li>a<ol><li>b</li><li>c<ol><li>d</li><li>e</li></ol></li></ol></li><li>f") != std::string::npos);
}

MT_TEST(merged_cells_become_spans) {
    const Folder folder;
    Sample sample;
    const auto cell = [](std::string_view properties, std::string_view text) { return "<w:tc><w:tcPr>" + std::string(properties) + "</w:tcPr>" + paragraph(text) + "</w:tc>"; };
    sample.body = "<w:tbl><w:tblPr><w:tblBorders><w:top w:val=\"single\" w:sz=\"8\"/><w:insideH w:val=\"single\" w:sz=\"4\"/></w:tblBorders></w:tblPr>"
        "<w:tblGrid><w:gridCol w:w=\"1000\"/><w:gridCol w:w=\"2000\"/><w:gridCol w:w=\"1000\"/></w:tblGrid><w:tr>" +
        cell("<w:gridSpan w:val=\"2\"/>", "a") + cell("<w:vMerge w:val=\"restart\"/>", "b") + "</w:tr><w:tr>" + cell("", "c") + cell("", "d") + cell("<w:vMerge/>", "") + "</w:tr></w:tbl>";
    const auto document = read(folder, sample);
    const auto& table = document.blocks.at(0);
    MT_CHECK(table.kind == Block::Kind::Table && table.rows.size() == 2);
    MT_CHECK(table.rows[0].cells.size() == 2 && table.rows[1].cells.size() == 2);
    MT_CHECK(table.rows[0].cells[0].columns == 2 && table.rows[0].cells[1].rows == 2);
    MT_CHECK(table.rows[0].cells[0].edges[0].widthPt == 1 && table.rows[1].cells[0].edges[0].widthPt == 0.5 && table.rows[1].cells[0].edges[2].widthPt == 0);
}

MT_TEST(fields_show_results_page_numbers_and_links_but_not_code) {
    const Folder folder;
    Sample sample;
    const auto field = [](std::string_view code, std::string_view result) {
        return "<w:r><w:fldChar w:fldCharType=\"begin\"/></w:r><w:r><w:instrText>" + std::string(code) + "</w:instrText></w:r><w:r><w:fldChar w:fldCharType=\"separate\"/></w:r><w:r><w:t>" +
            std::string(result) + "</w:t></w:r><w:r><w:fldChar w:fldCharType=\"end\"/></w:r>";
    };
    sample.body = "<w:p>" + field(" PAGE ", "7") + field(" HYPERLINK \"https://example.com/\" ", "сайт") + field(" HYPERLINK \"javascript:alert(1)\" ", "зло") + field(" DATE ", "сегодня") +
        "<w:del><w:r><w:delText>удалено</w:delText></w:r></w:del><w:ins><w:r><w:t> вставлено</w:t></w:r></w:ins></w:p>";
    const auto document = read(folder, sample);
    const auto& content = document.blocks.at(0).content;
    MT_CHECK(content.at(0).kind == Inline::Kind::PageNumber);
    MT_CHECK(content.at(1).text == "сайт" && content.at(1).link == "https://example.com/");
    MT_CHECK(content.at(2).link.empty());
    MT_EQ(plainText(content), "сайтзлосегодня вставлено");
}

MT_TEST(formulas_become_mathml_and_readable_text) {
    const Folder folder;
    Sample sample;
    const auto run = [](std::string_view text) { return "<m:r><m:t>" + std::string(text) + "</m:t></m:r>"; };
    sample.body = "<w:p><m:oMath>" + run("y=") + "<m:f><m:num>" + run("a+1,5") + "</m:num><m:den>" + run("b") + "</m:den></m:f><m:rad><m:deg/><m:e>" + run("x&lt;2") + "</m:e></m:rad></m:oMath></w:p>";
    const auto document = read(folder, sample);
    const auto& formula = document.blocks.at(0).content.at(0);
    MT_EQ(formula.text, "y=(a+1,5)/b√(x<2)");
    MT_CHECK(formula.mathml.find("<mfrac><mrow><mi>a</mi><mo>+</mo><mn>1,5</mn></mrow><mrow><mi>b</mi></mrow></mfrac>") != std::string::npos);
    MT_CHECK(formula.mathml.find("<mo>&lt;</mo>") != std::string::npos);
}

MT_TEST(formulas_keep_their_size_and_typed_brackets) {
    const Folder folder;
    Sample sample;
    sample.body = "<w:p><m:oMath><m:r><m:rPr><m:sty m:val=\"p\"/></m:rPr><w:rPr><w:sz w:val=\"18\"/></w:rPr><m:t>a=-{1,2}</m:t></m:r><m:r><m:t>b</m:t></m:r></m:oMath></w:p>";
    const auto document = read(folder, sample);
    const auto& formula = document.blocks.at(0).content.at(0);
    MT_EQ(formula.style.sizePt, 9.0);
    MT_CHECK(formula.mathml.find("<mo form=\"prefix\">\xE2\x88\x92</mo><mo stretchy=\"false\">{</mo>") != std::string::npos);
}

MT_TEST(notes_pictures_and_outside_links_are_handled) {
    const Folder folder;
    Sample sample;
    const std::string drawing = "<w:r><w:drawing><wp:inline><wp:extent cx=\"1270000\" cy=\"635000\"/><wp:docPr descr=\"Схема &quot;А&quot;\"/><a:blip r:embed=\"";
    sample.links = relationship("p", "image", "media/i.png") + relationship("q", "image", "https://example.com/x.png", true) + relationship("up", "image", "../../../../secret.png");
    sample.body = "<w:p>" + drawing + "p\"/></wp:inline></w:drawing></w:r>" + drawing + "q\"/></wp:inline></w:drawing></w:r>" + drawing + "up\"/></wp:inline></w:drawing></w:r>"
        "<w:r><w:footnoteReference w:id=\"2\"/></w:r></w:p>";
    sample.more = {{"word/media/i.png", "\x89PNG\r\n\x1a\nrest"}, {"word/footnotes.xml", "<w:footnotes" + std::string(spaces) + "><w:footnote w:id=\"0\" w:type=\"separator\"/><w:footnote w:id=\"2\">" +
        paragraph("Сноска") + "</w:footnote></w:footnotes>"}};
    const auto document = read(folder, sample);
    const auto& content = document.blocks.at(0).content;
    MT_EQ(content.size(), std::size_t{2});
    MT_CHECK(content[0].kind == Inline::Kind::Image && content[0].widthPt == 100 && content[0].heightPt == 50);
    MT_CHECK(content[1].kind == Inline::Kind::Note && plainText(document.notes.at(0).at(0).content) == "Сноска");
    MT_EQ(document.notices.size(), std::size_t{1});
    const auto page = styledHtml(document, false);
    MT_CHECK(page.files.size() == 1 && page.html.find("alt=\"Схема &quot;А&quot;\"") != std::string::npos);
    MT_CHECK(page.html.find("example.com") == std::string::npos);
}

MT_TEST(text_from_a_document_cannot_break_out_of_the_page) {
    const Folder folder;
    Sample sample;
    sample.body = "<w:p><w:r><w:rPr><w:rFonts w:ascii=\"x&quot;;}&lt;/style&gt;&lt;script&gt;\"/></w:rPr><w:t>&lt;script&gt;alert(1)&lt;/script&gt;</w:t></w:r></w:p>";
    const auto html = styledHtml(read(folder, sample), true).html;
    MT_CHECK(html.find("<script") == std::string::npos);
    MT_EQ(html.find("</style>"), html.rfind("</style>"));
}

MT_TEST(damaged_locked_and_foreign_files_are_clear_errors) {
    const Folder folder;
    const auto put = [&](const wchar_t* name, std::string_view text) {
        auto file = mt::formats::OutputFile::create(folder / name);
        MT_CHECK((*file)->write(mt::formats::asBytes(text)));
        MT_CHECK((*file)->commit());
        return folder / name;
    };
    MT_EQ(readDocx(put(L"locked.docx", "\xD0\xCF\x11\xE0\xA1\xB1\x1A\xE1rest")).error().key, "error.documents.old_or_locked");
    MT_CHECK(!readDocx(put(L"text.docx", "hello")));
    MT_CHECK(!readDocx(put(L"empty.docx", "")));
    documents_test::writeZip(folder / L"zip.docx", {{"a.txt", "a"}});
    MT_EQ(readDocx(folder / L"zip.docx").error().key, "error.documents.not_docx");
    std::stop_source stop;
    stop.request_stop();
    documents_test::writeZip(folder / L"stop.docx", {{"word/document.xml", "<w:document" + std::string(spaces) + "><w:body/></w:document>"}});
    ReadOptions options;
    options.stop = stop.get_token();
    MT_CHECK(readDocx(folder / L"stop.docx", options).cancelled());
}

MT_TEST(a_docx_becomes_pdf_markdown_text_and_html_without_office) {
    const Folder folder;
    Sample sample;
    sample.styles = "<w:style w:type=\"paragraph\" w:styleId=\"h\"><w:name w:val=\"heading 1\"/></w:style>";
    sample.body = paragraph("Заголовок", "<w:pStyle w:val=\"h\"/>") + paragraph("Текст") + "<w:sectPr><w:pgSz w:w=\"11906\" w:h=\"16838\"/></w:sectPr>";
    read(folder, sample);
    const auto pdf = convertDocument(folder / L"a.docx", folder / L"a.pdf");
    MT_CHECK(pdf && pdf->notices == std::vector<Notice>{{"notice.documents.layout", ""}});
    MT_CHECK(documents_test::readFile(folder / L"a.pdf").starts_with("%PDF-"));
    MT_CHECK(convertDocument(folder / L"a.docx", folder / L"a.md"));
    MT_CHECK(documents_test::readFile(folder / L"a.md").starts_with("# Заголовок\n\nТекст"));
    MT_CHECK(convertDocument(folder / L"a.docx", folder / L"a.txt"));
    MT_CHECK(documents_test::readFile(folder / L"a.txt").starts_with("Заголовок\r\n"));
    MT_CHECK(convertDocument(folder / L"a.docx", folder / L"a.html"));
    MT_CHECK(!convertDocument(folder / L"a.docx", folder / L"a.xyz"));
}
