#include "formats/xml.h"
#include "formats/zip.h"

#include "support.h"

#include <cstdio>

using namespace mt::formats;
using namespace mt::formats::test;

namespace {

std::string trace(ByteView bytes, XmlOptions options = {}) {
    MemorySource source(bytes);
    XmlReader reader(source, options);
    std::string result;
    while (true) {
        const auto event = reader.next();
        if (!event) return result + "!" + failure(event) + "@" + event.error().detail;
        switch (*event) {
        case XmlEvent::StartElement:
            result += "<" + std::string(reader.name());
            if (!reader.namespaceUri().empty()) result += "{" + std::string(reader.namespaceUri()) + "}";
            for (const auto& attribute : reader.attributes()) {
                result += " " + attribute.name + (attribute.uri.empty() || attribute.uri == xmlnsNamespaceUri ? "" : "{" + attribute.uri + "}") + "=" + attribute.value;
            }
            result += ">";
            break;
        case XmlEvent::EndElement: result += "</" + std::string(reader.name()) + ">"; break;
        case XmlEvent::Text: result += "[" + std::string(reader.text()) + "]"; break;
        case XmlEvent::Comment: result += "#" + std::string(reader.text()) + "#"; break;
        case XmlEvent::ProcessingInstruction: result += "?" + std::string(reader.name()) + ":" + std::string(reader.text()) + "?"; break;
        case XmlEvent::EndDocument: return result;
        }
    }
}

std::string trace(std::string_view text, XmlOptions options = {}) {
    return trace(asBytes(text), options);
}

std::string written(const std::function<void(XmlWriter&)>& build, XmlWriteOptions options = {.declaration = false}) {
    MemorySink sink(1u << 20);
    XmlWriter writer(sink, options);
    build(writer);
    const Status status = writer.finish();
    return status ? std::string(asText(sink.bytes())) : "!" + failure(status);
}

}

MT_TEST(xml_reads_structure) {
    MT_SAME(trace("<a/>"), "<a></a>");
    MT_SAME(trace("<?xml version='1.0'?>\r\n<!-- c --><a x='1' y = \"2\" >t<b/>u</a >\n<?p q r?>"), "# c #<a x=1 y=2>[t]<b></b>[u]</a>?p:q r?");
    MT_SAME(trace("<a>&lt;&amp;&#x41;&#1078;&quot;<![CDATA[<&]]]]>z</a>"), "<a>[<&A\xD0\xB6\"<&]]z]</a>");
    MT_SAME(trace("<a b='x&#10;y\nz&amp;'>1\r\n2\r3</a>"), "<a b=x\ny z&>[1\n2\n3]</a>");
    MT_SAME(trace("<!DOCTYPE a [<!ENTITY x \"]>\"> <!-- ]> --> <?p ]> ?>]><a>1</a>"), "<a>[1]</a>");
}

MT_TEST(xml_reads_namespaces) {
    MT_SAME(trace("<a xmlns='u' xmlns:p='v' p:x='1' y='2'><p:b xmlns='w'><c/></p:b><c xmlns=''/></a>"),
        "<a{u} xmlns=u xmlns:p=v p:x{v}=1 y=2><p:b{v} xmlns=w><c{w}></c></p:b><c xmlns=></c></a>");
    MT_SAME(trace("<a xml:lang='ru'/>"), "<a xml:lang{http://www.w3.org/XML/1998/namespace}=ru></a>");
    MT_SAME(trace("<p:a/>"), "!xml.namespace@1:7 p");
    MT_SAME(trace("<a xmlns:p='u' xmlns:q='u' p:x='1' q:x='2'/>").substr(0, 24), "!xml.duplicate_attribute");
}

MT_TEST(xml_reads_encodings) {
    const std::string body = "<a б='в'>Привет</a>";
    const std::string expected = "<a б=в>[Привет]</a>";
    MT_SAME(trace(body), expected);
    MT_SAME(trace("\xEF\xBB\xBF" + body), expected);
    for (const Encoding encoding : {Encoding::Windows1251, Encoding::Koi8R, Encoding::Cp866}) {
        const std::string text = "<?xml version=\"1.0\" encoding=\"" + std::string(encodingName(encoding)) + "\"?>" + body;
        MT_SAME(trace(ok(encodeText(text, encoding)).bytes), expected);
    }
    for (const Encoding encoding : {Encoding::Utf16Le, Encoding::Utf16Be}) {
        for (const bool bom : {false, true}) {
            MT_SAME(trace(ok(encodeText("<?xml version='1.0' encoding='utf-16'?>" + body, encoding, {.bom = bom})).bytes), expected);
        }
    }
    MT_SAME(trace("<?xml version='1.0' encoding='utf-16'?><a/>"), "<a></a>");
    MT_SAME(trace("<?xml version='1.0' encoding='big5'?><a/>"), "!xml.encoding@big5");
    MT_SAME(trace("<a>\xFF</a>").substr(0, 15), "!xml.characters");
}

MT_TEST(xml_reads_additional_declared_encodings) {
    MT_SAME(trace("<?xml version='1.0' encoding='ISO-8859-5'?><a>\xB6\xD0</a>"), "<a>[\u0416\u0430]</a>");
    MT_SAME(trace("<?xml version='1.0' encoding='windows-1250'?><a>\xA3\xE8</a>"), "<a>[\u0141\u010D]</a>");
    MT_SAME(trace("<?xml version='1.0' encoding='koi8-u'?><a>\xBD\xB7\xAE\xBE</a>"), "<a>[\u0490\u0407\u255D\u256C]</a>");
}

MT_TEST(xml_tree_limits_materialized_nodes) {
    const ByteView document = asBytes("<!--before--><a>text<!--inside--><b/></a><!--after-->");
    MT_EQ(ok(parseXml(document, {.maxNodes = 3})).children.size(), 2u);
    MT_EQ(ok(parseXml(document, {.comments = true, .maxNodes = 4})).children.size(), 3u);
    const auto tooMany = parseXml(document, {.comments = true, .maxNodes = 3});
    MT_CHECK(!tooMany);
    MT_EQ(tooMany.error().key, "error.formats.too_large");
    MT_EQ(tooMany.error().detail, "3");
    MT_EQ(failure(parseXml(asBytes("<a/>"), {.maxNodes = 0})), "too_large");
}

MT_TEST(xml_reports_errors_with_position) {
    MT_SAME(trace("<a>\n  <b></c>\n</a>"), "<a>[\n  ]<b>!xml.mismatched_tag@2:9 c");
    MT_SAME(trace(""), "!xml.empty@1:1");
    MT_SAME(trace("<a>"), "<a>!truncated@1:4");
    MT_SAME(trace("<a"), "!truncated@1:3");
    MT_SAME(trace("<a/><b/>"), "<a></a>!xml.syntax@1:6 second root");
    MT_SAME(trace("<a/>x"), "<a></a>!xml.syntax@1:5 text outside root");
    MT_SAME(trace("<a>&nbsp;</a>"), "<a>!xml.entity@1:4 nbsp");
    MT_SAME(trace("<a>&#0;</a>").substr(0, 18), "<a>!xml.characters");
    MT_SAME(trace("<a x='1' x='2'/>").substr(0, 24), "!xml.duplicate_attribute");
    MT_SAME(trace("<a x=1/>").substr(0, 11), "!xml.syntax");
    MT_SAME(trace("<a>\x01</a>").substr(0, 18), "<a>!xml.characters");
    std::string deep;
    for (int level = 0; level < 600; ++level) deep += "<a>";
    MT_CHECK(trace(deep).find("!xml.depth") != std::string::npos);
    MT_SAME(trace("<a>12345</a>", {.maxTokenBytes = 4}).substr(0, 13), "<a>!too_large");
}

MT_TEST(xml_ignores_dtd_entities) {
    const std::string bomb = "<!DOCTYPE a [<!ENTITY x 'xxxx'><!ENTITY y '&x;&x;'><!ENTITY f SYSTEM 'file:///c:/windows/win.ini'>]>";
    MT_SAME(trace(bomb + "<a>&y;</a>").substr(0, 14), "<a>!xml.entity");
    MT_SAME(trace(bomb + "<a>&f;</a>").substr(0, 14), "<a>!xml.entity");
    MT_SAME(trace(bomb + "<a>&f;</a>", {.recover = true}), "<a>[&f;]</a>");
}

MT_TEST(xml_recovers_small_mistakes) {
    MT_SAME(trace("<a l:href='x'>a & b &nbsp;\x01 &zz; \xFF</a>", {.recover = true}), "<a l:href=x>[a & b \xC2\xA0 &zz; \xEF\xBF\xBD]</a>");
    MT_SAME(trace("<a>&nbsp;&mdash;</a>", {.htmlEntities = true}), "<a>[\xC2\xA0—]</a>");
}

MT_TEST(xml_text_chunks_and_helpers) {
    const std::string big(300000, 'q');
    const std::string text = "<r><a>x<b>y</b>z</a><skip><a/><a>1</a></skip><big>" + big + "</big></r>";
    MemorySource source(asBytes(text));
    XmlReader reader(source, {.textChunkBytes = 1000});
    MT_CHECK(ok(reader.next()) == XmlEvent::StartElement);
    MT_CHECK(ok(reader.next()) == XmlEvent::StartElement);
    MT_EQ(ok(reader.readElementText()), "xyz");
    MT_CHECK(ok(reader.next()) == XmlEvent::StartElement && reader.name() == "skip");
    ok(reader.skipElement());
    MT_CHECK(ok(reader.next()) == XmlEvent::StartElement && reader.name() == "big");
    std::string joined;
    unsigned parts = 0;
    while (ok(reader.next()) == XmlEvent::Text) {
        joined += reader.text();
        ++parts;
    }
    MT_CHECK(joined == big && parts > 1);
    std::stop_source stop;
    stop.request_stop();
    MT_SAME(trace("<a/>", {.stop = stop.get_token()}), "!cancelled@");
}

MT_TEST(xml_writer_escapes) {
    MT_SAME(written([](XmlWriter& writer) { writer.start("a").attribute("x", "<\"&'\n>").text("1 < 2 & \"3\" ]]>\r").element("b", "").end(); }),
        "<a x=\"&lt;&quot;&amp;'&#10;&gt;\">1 &lt; 2 &amp; \"3\" ]]&gt;&#13;<b/></a>");
    MT_SAME(written([](XmlWriter& writer) { writer.start("a").cdata("x]]>y").comment("a--b-").end(); }), "<a><![CDATA[x]]]]><![CDATA[>y]]><!--a- -b- --></a>");
    MT_SAME(written([](XmlWriter& writer) { writer.start("a").text("\x01\xFF").end(); }), "<a>\xEF\xBF\xBD\xEF\xBF\xBD</a>");
    MT_SAME(written([](XmlWriter& writer) { writer.start("a").start("b").end().element("c", "t").end(); }, {.indent = 2}),
        "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<a>\n  <b/>\n  <c>t</c>\n</a>\n");
    MT_SAME(written([](XmlWriter& writer) { writer.start("a"); }), "!xml.name");
    MT_SAME(written([](XmlWriter& writer) { writer.start("a b").end(); }), "!xml.name");
    MT_SAME(written([](XmlWriter& writer) { writer.start("a").attribute("x", "1").attribute("x", "2").end(); }), "!xml.duplicate_attribute");
    MT_SAME(written([](XmlWriter&) {}), "!xml.name");
    MT_SAME(escapeXml("<a>"), "&lt;a&gt;");
}

MT_TEST(xml_tree_round_trip) {
    const ZipReader archive = ok(ZipReader::open(fixture(L"letter.docx")));
    const auto part = ok(archive.openEntry(*archive.find("word/document.xml")));
    const XmlNode tree = ok(parseXml(*part));
    MT_EQ(tree.name, "w:document");
    MT_EQ(tree.localName(), "document");
    MT_CHECK(tree.child("body"));
    MT_CHECK(tree.textContent().find("Договор № 5") != std::string::npos);
    MemorySink sink(1u << 22);
    XmlWriter writer(sink, {.standalone = true});
    writeXml(writer, tree);
    ok(writer.finish());
    MT_SAME(trace(sink.bytes()), trace(ok(archive.read("word/document.xml", 1u << 22))));
    MT_EQ(failure(parseXml(sink.bytes(), {.maxBytes = 100})), "too_large");
    const XmlNode sheet = ok(parseXml(ok(ok(ZipReader::open(fixture(L"table.xlsx"))).read("xl/sharedStrings.xml", 1u << 20))));
    MT_CHECK(sheet.textContent().find("Иван") != std::string::npos);
    MT_CHECK(sheet.child("si") && !sheet.child("none") && sheet.attribute("count"));
}

MT_TEST(fuzz_xml) {
    const std::vector<std::string> seeds{
        "<?xml version=\"1.0\" encoding=\"utf-8\"?><!DOCTYPE a [<!ENTITY x 'y'>]><a xmlns:p='u' p:q='1 &amp; 2'><b>&#65;<![CDATA[z]]></b><!-- c --></a>",
        "<r><c r=\"A1\" t=\"s\"><v>1</v></c><c r=\"B1\"><f>SUM(A1:A2)</f></c>\r\n</r>", "<a><a><a><a>x</a></a></a></a>"};
    Random random(4001);
    unsigned good = 0;
    for (unsigned round = 0; round < fuzzRounds(120000); ++round) {
        const std::string& seed = seeds[random.below(3)];
        Bytes bytes(seed.begin(), seed.end());
        mutate(bytes, random);
        const auto tree = parseXml(bytes, {.reader = {.recover = random.below(2) != 0, .htmlEntities = random.below(2) != 0}});
        if (!tree) continue;
        ++good;
        MemorySink sink(1u << 20);
        XmlWriter writer(sink);
        writeXml(writer, *tree);
        if (writer.finish()) MT_CHECK(parseXml(sink.bytes(), {.reader = {.recover = true}}));
    }
    MT_CHECK(good > 0);
}

MT_TEST(speed_xml) {
    std::string text = "<worksheet>";
    while (text.size() < (fuzzRounds(20) == 20 ? 40000000u : 2000000u)) {
        text += "<row r=\"12\"><c r=\"A12\" t=\"s\"><v>1523</v></c><c r=\"B12\"><v>0.25</v></c><c r=\"C12\" t=\"inlineStr\"><is><t>Строка таблицы &amp; текст</t></is></c></row>";
    }
    text += "</worksheet>";
    const double speed = measureMegabytesPerSecond(text.size(), [&] {
        MemorySource source(asBytes(text));
        XmlReader reader(source);
        while (ok(reader.next()) != XmlEvent::EndDocument) {}
    }, 3);
    std::printf("SPEED xml pull reader %.0f MB/s\n", speed);
}
