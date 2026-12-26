#include "formats/html.h"
#include "formats/markdown.h"
#include "formats/xml.h"
#include "formats/zip.h"

#include "support.h"

#include <windows.h>

#include <thread>

using namespace mt::formats;
using namespace mt::formats::test;

namespace {

std::string times(std::string_view text, std::size_t count) {
    std::string result;
    while (count--) result += text;
    return result;
}

ZipReader archiveOf(const std::string& name) {
    MemorySink sink(1u << 26);
    ZipWriter writer(sink);
    ok(writer.add(name, asBytes("x")));
    ok(writer.finish());
    return ok(ZipReader::open(sink.take()));
}

}

MT_TEST(review_html_page_with_long_ascii_head_keeps_declared_encoding) {
    const std::string page = "<meta charset=windows-1251><style>" + times("a{color:red}\n", 25000) + "</style><p>Привет, это страница";
    const Bytes bytes = ok(encodeText(page, Encoding::Windows1251)).bytes;
    MT_EQ(ok(decodeHtml(bytes)).invalidSequences, 0u);
}

MT_TEST(review_text_with_long_ascii_head_is_detected) {
    const Bytes bytes = ok(encodeText(times("id;name;value\n", 20000) + "Привет, это таблица", Encoding::Windows1251)).bytes;
    MT_EQ(ok(decodeText(bytes)).invalidSequences, 0u);
}

MT_TEST(review_html_nested_captions_are_written_once) {
    const std::string page = times("<table><caption><table><tr><td>", 14) + "x";
    MT_EQ(htmlToText(ok(parseHtml(page))), "x\n");
}

MT_TEST(review_html_reopened_formats_do_not_multiply_memory) {
    const std::string page = "<p><b class=\"" + std::string(50000, 'a') + "\">" + times("<p>x", 2000);
    const auto tree = parseHtml(page);
    MT_CHECK(!tree || writeHtml(*tree).size() < page.size() * 20);
}

MT_TEST(review_zip_cut_name_has_no_trailing_space) {
    const TemporaryFolder folder;
    const ExtractReport report = ok(extractZip(archiveOf(std::string(239, 'a') + " " + std::string(30, 'b')), folder.path() / "out"));
    MT_CHECK(!report.files[0].native().ends_with(L" "));
}

MT_TEST(review_zip_deep_folders_stop_quickly) {
    const TemporaryFolder folder;
    std::stop_source stop;
    ULONGLONG asked = 0;
    std::jthread killer([&] {
        Sleep(200);
        asked = GetTickCount64();
        stop.request_stop();
    });
    const auto report = extractZip(archiveOf(times("a/", 6000) + "f"), folder.path() / "out", {.stop = stop.get_token()});
    const ULONGLONG finished = GetTickCount64();
    killer.join();
    MT_CHECK(!report && (finished < asked || finished - asked < 1000));
}

MT_TEST(review_xml_many_prefixes_are_not_quadratic) {
    std::string text = "<r";
    for (int index = 0; index < 30000; ++index) text += " xmlns:p" + std::to_string(index) + "='u'";
    text += ">" + times("<p0:a/>", 50000) + "</r>";
    const ULONGLONG start = GetTickCount64();
    ok(parseXml(asBytes(text)));
    MT_CHECK(GetTickCount64() - start < 1000);
}

MT_TEST(review_html_table_after_stray_row_in_svg) {
    const std::string result = writeHtml(ok(parseHtml("<svg><tr><svg><table>x</table>y")));
    MT_CHECK(result.find("<body>") != std::string::npos);
}
