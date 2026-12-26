#include "documents/books.h"

#include "formats/xml.h"
#include "support.h"

#include <algorithm>

using namespace mt::documents;
using namespace mt::formats;
using documents_test::Folder;

namespace {

constexpr std::string_view imageData = "iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAQAAAC1HAwCAAAAC0lEQVR42mP8/x8AAwMCAO+jyrkAAAAASUVORK5CYII=";
constexpr std::string_view fb2 = R"(<FictionBook xmlns="http://www.gribuser.ru/xml/fictionbook/2.0" xmlns:l="http://www.w3.org/1999/xlink">
<description><title-info><author><first-name>Иван</first-name><last-name>Иванов</last-name></author><book-title>Книга</book-title><coverpage><image l:href="#picture" alt="Обложка"/></coverpage><lang>ru</lang></title-info></description>
<body><section id="first"><title><p>Глава первая</p></title><p>Текст <strong>жирный</strong> <a type="note" l:href="#n">[1]</a> <a l:href="#second">Далее</a>.</p>
<cite><p>Цитата</p></cite><poem><stanza><v>Строка 1</v><v>Строка 2</v></stanza><stanza><v>Строка 3</v></stanza></poem>
<table><tr><th colspan="2">Графа</th></tr><tr><td>Один</td><td>Два</td></tr></table><p><image l:href="#picture" alt="Рисунок"/></p></section>
<section id="second"><title><p>Глава вторая</p></title><p>Конец.</p></section></body>
<body name="notes"><section id="n"><p>Примечание</p></section></body>)";

std::string sampleFb2(std::string_view encoding = "UTF-8") {
    return "<?xml version=\"1.0\" encoding=\"" + std::string(encoding) + "\"?>" + std::string(fb2)
        + "<binary id=\"picture\" content-type=\"image/png\">" + std::string(imageData) + "</binary></FictionBook>";
}

void put(const std::filesystem::path& file, ByteView bytes) {
    const auto output = OutputFile::create(file);
    MT_CHECK(output);
    MT_CHECK((*output)->write(bytes));
    MT_CHECK((*output)->commit());
}

std::string member(const ZipReader& archive, std::string_view name) {
    const auto bytes = archive.read(name, 1u << 20);
    MT_CHECK(bytes);
    return std::string(asText(*bytes));
}

std::vector<std::string> headings(const Document& document) {
    std::vector<std::string> names;
    for (const auto& block : document.blocks) if (block.kind == Block::Kind::Heading) names.push_back(plainText(block.content));
    return names;
}

const Block& find(const Document& document, Block::Kind kind) {
    const auto at = std::ranges::find(document.blocks, kind, &Block::kind);
    MT_CHECK(at != document.blocks.end());
    return *at;
}

const Inline& findInline(const Document& document, std::string_view text, Inline::Kind kind) {
    for (const auto& block : document.blocks) {
        for (const auto& part : block.content) if (part.kind == kind && part.text == text) return part;
    }
    throw std::runtime_error(std::string("Missing inline: ") + std::string(text));
}

bool targetExists(const Document& document, std::string_view value) {
    if (!value.starts_with('#')) return false;
    for (const auto& block : document.blocks) {
        for (const auto& part : block.content) if (part.kind == Inline::Kind::Anchor && part.text == value.substr(1)) return true;
    }
    return false;
}

bool notice(const Document& document, std::string_view key) {
    return std::ranges::any_of(document.notices, [&](const Notice& item) { return item.key == key; });
}

void checkFb2(const Document& document) {
    MT_EQ(document.title, "Книга");
    MT_EQ(document.author, "Иван Иванов");
    MT_EQ(document.language, "ru");
    MT_EQ(headings(document), (std::vector<std::string>{"Глава первая", "Глава вторая"}));
    MT_EQ(document.pictures.size(), std::size_t{1});
    MT_EQ(document.pictures[0].type, "image/png");
    MT_EQ(document.blocks.front().content.back().kind, Inline::Kind::Image);
    MT_EQ(findInline(document, "Рисунок", Inline::Kind::Image).index, std::size_t{0});
    MT_CHECK(findInline(document, "жирный", Inline::Kind::Text).style.bold);
    MT_EQ(findInline(document, "[1]", Inline::Kind::Note).index, std::size_t{0});
    MT_EQ(plainText(document.notes.at(0).at(0).content), "Примечание");
    MT_CHECK(targetExists(document, findInline(document, "Далее", Inline::Kind::Text).link));
    MT_CHECK(std::ranges::any_of(document.blocks, [](const Block& block) { return block.quote == 1 && plainText(block.content) == "Цитата"; }));
    MT_EQ(plainText(find(document, Block::Kind::Code).content), "Строка 1\nСтрока 2\n\nСтрока 3");
    const auto& table = find(document, Block::Kind::Table);
    MT_EQ(table.rows.size(), std::size_t{2});
    MT_CHECK(table.rows.at(0).header && table.rows.at(0).cells.at(0).columns == 2);
    MT_EQ(plainText(table.rows.at(1).cells.at(1).blocks.at(0).content), "Два");
}

std::string xhtml(std::string_view body) {
    return "<html xmlns=\"http://www.w3.org/1999/xhtml\" xmlns:epub=\"http://www.idpf.org/2007/ops\"><head><title>Chapter</title></head><body>"
        + std::string(body) + "</body></html>";
}

std::vector<std::pair<std::string, std::string>> epub2() {
    return {
        {"META-INF/container.xml", "<container><rootfiles><rootfile full-path=\"OPS/book.opf\" media-type=\"application/oebps-package+xml\"/></rootfiles></container>"},
        {"OPS/book.opf", R"(<package version="2.0" xmlns:dc="http://purl.org/dc/elements/1.1/"><metadata><dc:title>Test</dc:title>
<dc:creator>Author</dc:creator><dc:language>en</dc:language><meta name="cover" content="image"/></metadata><manifest>
<item id="late" href="chapters/two.xhtml" media-type="application/xhtml+xml"/>
<item id="early" href="chapters/one%20a.xhtml" media-type="application/xhtml+xml"/>
<item id="ncx" href="toc.ncx" media-type="application/x-dtbncx+xml"/>
<item id="image" href="art/a.png" media-type="image/png"/></manifest><spine toc="ncx"><itemref idref="early"/><itemref idref="late"/></spine></package>)"},
        {"OPS/toc.ncx", R"(<ncx><navMap><navPoint><navLabel><text>First &amp; foremost</text></navLabel><content src="chapters/one%20a.xhtml"/></navPoint>
<navPoint><navLabel><text>Second</text></navLabel><content src="chapters/two.xhtml#here"/></navPoint></navMap></ncx>)"},
        {"OPS/chapters/one a.xhtml", xhtml(R"(<p>First <a href="./two.xhtml#%68ere">go</a></p><p><img src="../art/a.png" alt="picture"/><img src="../../../outside.png" alt="blocked"/></p><script>hidden()</script>)")},
        {"OPS/chapters/two.xhtml", xhtml(R"(<div id="here"><p>Second text.</p></div><p><a class="noteref" href="#n">[2]</a></p><div class="footnote" id="n"><p>A note.</p></div>)")},
        {"OPS/art/a.png", std::string("\x89PNG\r\n\x1a\n", 8) + "fixture-image"}
    };
}

}

MT_TEST(books_fb2_reads_utf8_windows1251_and_zip) {
    const Folder folder;
    put(folder / L"a.fb2", asBytes(sampleFb2()));
    auto utf = readFb2(folder / L"a.fb2");
    MT_CHECK(utf);
    checkFb2(*utf);
    const auto legacy = encodeText(sampleFb2("windows-1251"), Encoding::Windows1251);
    MT_CHECK(legacy && legacy->unrepresentableCount == 0);
    put(folder / L"legacy.fb2", legacy->bytes);
    auto windows = readFb2(folder / L"legacy.fb2");
    MT_CHECK(windows);
    checkFb2(*windows);
    documents_test::writeZip(folder / L"a.fb2.zip", {{"extra.txt", "ignored"}, {"books/A.FB2", sampleFb2()}});
    auto zip = readFb2(folder / L"a.fb2.zip");
    MT_CHECK(zip);
    checkFb2(*zip);
}

MT_TEST(books_fb2_writes_structure_and_round_trips) {
    const Folder folder;
    put(folder / L"in.fb2", asBytes(sampleFb2()));
    const auto original = readFb2(folder / L"in.fb2");
    MT_CHECK(original);
    MT_CHECK(writeFb2(*original, folder / L"out.fb2"));
    const auto bytes = documents_test::readFile(folder / L"out.fb2");
    MT_CHECK(bytes.find("<poem><stanza>") != bytes.npos && bytes.find("<body name=\"notes\">") != bytes.npos && bytes.find("<coverpage>") != bytes.npos);
    MT_CHECK(parseXml(asBytes(bytes)));
    const auto roundTrip = readFb2(folder / L"out.fb2");
    MT_CHECK(roundTrip);
    checkFb2(*roundTrip);
    MT_EQ(roundTrip->pictures.front().bytes, original->pictures.front().bytes);
}

MT_TEST(books_epub2_reads_spine_ncx_images_cover_and_encoded_links) {
    const Folder folder;
    documents_test::writeZip(folder / L"a.epub", epub2());
    const auto book = readEpub(folder / L"a.epub");
    MT_CHECK(book);
    MT_EQ(book->title, "Test");
    MT_EQ(book->author, "Author");
    MT_EQ(book->language, "en");
    MT_EQ(headings(*book), (std::vector<std::string>{"First & foremost", "Second"}));
    MT_EQ(book->pictures.size(), std::size_t{1});
    MT_EQ(book->blocks.front().content.back().kind, Inline::Kind::Image);
    MT_EQ(findInline(*book, "picture", Inline::Kind::Image).index, std::size_t{0});
    MT_CHECK(targetExists(*book, findInline(*book, "go", Inline::Kind::Text).link));
    MT_CHECK(notice(*book, "notice.documents.external_picture"));
    MT_EQ(findInline(*book, "[2]", Inline::Kind::Note).index, std::size_t{0});
    MT_EQ(plainText(book->notes.at(0).at(0).content), "A note.");
    MT_CHECK(std::ranges::none_of(book->blocks, [](const Block& block) { return plainText(block.content).find("hidden()") != std::string::npos; }));
}

MT_TEST(books_epub3_preserves_book_and_writes_package_nav_ncx_and_stored_mimetype) {
    const Folder folder;
    put(folder / L"in.fb2", asBytes(sampleFb2()));
    const auto original = readFb2(folder / L"in.fb2");
    MT_CHECK(original);
    MT_CHECK(writeEpub(*original, folder / L"out.epub"));
    const auto zip = ZipReader::open(folder / L"out.epub");
    MT_CHECK(zip && !zip->entries().empty());
    MT_EQ(zip->entries().front().name, "mimetype");
    MT_EQ(zip->entries().front().method, 0);
    MT_EQ(zip->entries().front().headerOffset, std::uint64_t{0});
    MT_EQ(member(*zip, "mimetype"), "application/epub+zip");
    const auto raw = documents_test::readFile(folder / L"out.epub");
    MT_CHECK(raw.size() > 30 && raw[28] == 0 && raw[29] == 0);
    const auto opf = member(*zip, "EPUB/package.opf");
    MT_CHECK(opf.find("version=\"3.0\"") != opf.npos && opf.find("properties=\"cover-image\"") != opf.npos);
    const auto first = member(*zip, "EPUB/chapter-1.xhtml");
    const auto second = member(*zip, "EPUB/chapter-2.xhtml");
    MT_CHECK(first.find("chapter-2.xhtml#") != first.npos && second.find("Глава вторая") != second.npos);
    MT_CHECK(member(*zip, "EPUB/nav.xhtml").find("epub:type=\"toc\"") != std::string::npos);
    MT_CHECK(member(*zip, "EPUB/toc.ncx").find("chapter-2.xhtml#heading-") != std::string::npos);
    for (const auto& entry : zip->entries()) {
        if (entry.name.ends_with(".xml") || entry.name.ends_with(".opf") || entry.name.ends_with(".ncx") || entry.name.ends_with(".xhtml")) {
            MT_CHECK(parseXml(asBytes(member(*zip, entry.name))));
        }
    }
    const auto roundTrip = readEpub(folder / L"out.epub");
    MT_CHECK(roundTrip);
    checkFb2(*roundTrip);
    MT_EQ(roundTrip->pictures.front().bytes, original->pictures.front().bytes);
}

MT_TEST(books_epub3_nav_labels_and_footnotes_work_without_ncx) {
    const Folder folder;
    auto parts = epub2();
    parts[1].second = R"(<package version="3.0"><manifest><item id="n" href="nav.xhtml" properties="nav" media-type="application/xhtml+xml"/>
<item id="missing" href="missing.xhtml" media-type="application/xhtml+xml"/>
<item id="c" href="chapter.xhtml" media-type="application/xhtml+xml"/><item id="notes" href="notes.xhtml" media-type="application/xhtml+xml"/>
</manifest><spine><itemref idref="missing"/><itemref idref="c"/><itemref idref="notes" linear="no"/></spine></package>)";
    parts.resize(2);
    parts.emplace_back("OPS/nav.xhtml", xhtml(R"(<nav epub:type="toc"><ol><li><a href="chapter.xhtml#section">TOC title</a></li></ol></nav>)"));
    parts.emplace_back("OPS/chapter.xhtml", xhtml(R"(<section id="section"><h1>Visible title</h1><p><a href="notes.xhtml#foot" epub:type="noteref">[x]</a> <a href="notes.xhtml#foot">[y]</a></p></section>)"));
    parts.emplace_back("OPS/notes.xhtml", xhtml(R"(<aside id="foot" epub:type="footnote"><p>Footnote <a href="chapter.xhtml#section" epub:type="backlink">back</a></p></aside>)"));
    documents_test::writeZip(folder / L"a.epub", parts);
    const auto book = readEpub(folder / L"a.epub");
    MT_CHECK(book);
    MT_EQ(headings(*book), (std::vector<std::string>{"TOC title", "Visible title"}));
    MT_EQ(findInline(*book, "[x]", Inline::Kind::Note).index, std::size_t{0});
    MT_EQ(findInline(*book, "[y]", Inline::Kind::Note).index, std::size_t{0});
    MT_CHECK(plainText(book->notes.at(0).at(0).content).find("back") == std::string::npos);
    MT_CHECK(notice(*book, "notice.documents.epub_spine"));
}

MT_TEST(books_bad_input_protection_limits_and_cancellation) {
    const Folder folder;
    put(folder / L"invalid.fb2", asBytes("<html/>"));
    const auto bad = readFb2(folder / L"invalid.fb2");
    MT_CHECK(!bad && bad.error().key == "error.documents.not_fb2");
    documents_test::writeZip(folder / L"many.fb2.zip", {{"a.fb2", sampleFb2()}, {"b.fb2", sampleFb2()}});
    const auto many = readFb2(folder / L"many.fb2.zip");
    MT_CHECK(!many && many.error().key == "error.documents.fb2_multiple");
    auto parts = epub2();
    parts.emplace_back("META-INF/encryption.xml", "<encryption><EncryptedData><CipherData><CipherReference URI=\"OEBPS/chapter.xhtml\"/></CipherData></EncryptedData></encryption>");
    documents_test::writeZip(folder / L"crypt.epub", parts);
    const auto crypt = readEpub(folder / L"crypt.epub");
    MT_CHECK(!crypt && crypt.error().key == "error.documents.book_encrypted");
    parts.back().second = "<encryption><EncryptedData><CipherData><CipherReference URI=\"fonts/a.otf\"/></CipherData></EncryptedData></encryption>";
    documents_test::writeZip(folder / L"fonts.epub", parts);
    MT_CHECK(readEpub(folder / L"fonts.epub"));
    ReadOptions limited;
    limited.maxXmlBytes = 5;
    const auto huge = readFb2(folder / L"invalid.fb2", limited);
    MT_CHECK(!huge && huge.error().key == "error.documents.book_limit");
    limited.maxXmlBytes = 10000;
    limited.maxPictureBytes = 1;
    put(folder / L"a.fb2", asBytes(sampleFb2()));
    const auto noPicture = readFb2(folder / L"a.fb2", limited);
    MT_CHECK(noPicture && noPicture->pictures.empty() && notice(*noPicture, "notice.documents.large_picture"));
    std::string deep = "<FictionBook><body>";
    for (int i = 0; i < 70; ++i) deep += "<section>";
    for (int i = 0; i < 70; ++i) deep += "</section>";
    deep += "</body></FictionBook>";
    put(folder / L"deep.fb2", asBytes(deep));
    const auto tooDeep = readFb2(folder / L"deep.fb2");
    MT_CHECK(!tooDeep && tooDeep.error().key == "error.documents.book_limit");
    std::stop_source stop;
    stop.request_stop();
    ReadOptions read;
    read.stop = stop.get_token();
    ConvertOptions write;
    write.stop = stop.get_token();
    MT_CHECK(readFb2(folder / L"a.fb2", read).cancelled());
    MT_CHECK(readEpub(folder / L"crypt.epub", read).cancelled());
    MT_CHECK(writeFb2({}, folder / L"stop.fb2", write).cancelled());
    MT_CHECK(writeEpub({}, folder / L"stop.epub", write).cancelled());
    MT_CHECK(!std::filesystem::exists(folder / L"stop.fb2") && !std::filesystem::exists(folder / L"stop.epub"));
}
