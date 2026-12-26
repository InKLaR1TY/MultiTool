#include "formats/html.h"

#include "support.h"

#include <cstdio>

using namespace mt::formats;
using namespace mt::formats::test;

namespace {

std::string tokens(std::string_view html) {
    HtmlTokenizer tokenizer(html);
    std::string result;
    while (true) {
        const HtmlToken& token = tokenizer.next();
        switch (token.kind) {
        case HtmlTokenKind::StartTag:
            result += "<" + token.name;
            for (const auto& attribute : token.attributes) result += " " + attribute.name + "=" + attribute.value;
            result += token.selfClosing ? "/>" : ">";
            break;
        case HtmlTokenKind::EndTag: result += "</" + token.name + ">"; break;
        case HtmlTokenKind::Text: result += "[" + token.text + "]"; break;
        case HtmlTokenKind::Comment: result += "#" + token.text + "#"; break;
        case HtmlTokenKind::Doctype: result += "!" + token.text + "!"; break;
        case HtmlTokenKind::End: return result;
        }
    }
}

HtmlNode fragment(std::string_view html) {
    return ok(parseHtml(html, {.fragment = true}));
}

std::string rebuilt(std::string_view html) {
    return writeHtml(fragment(html));
}

std::string plain(std::string_view html, const HtmlTextOptions& options = {}) {
    std::string text = htmlToText(ok(parseHtml(html)), options);
    if (text.ends_with('\n')) text.pop_back();
    return text;
}

std::string clean(std::string_view html, const HtmlSanitizeOptions& options = {}) {
    return writeHtml(ok(sanitizeHtml(fragment(html), options)).document);
}

}

MT_TEST(html_tokenizes) {
    MT_SAME(tokens("<!DOCTYPE html><P Class=a ID='b c' x=\"1&amp;2\" hidden>a &lt; b</p><br/>"), "!html!<p class=a id=b c x=1&2 hidden=>[a < b]</p><br/>");
    MT_SAME(tokens("a < b <3 </ x <"), "[a < b <3 </ x <]");
    MT_SAME(tokens("<!-- a -- b --><!--><!-- end --!>x<!foo><?php ?>"), "# a -- b #### end #[x]#foo##?php ?#");
    MT_SAME(tokens("<script>if (a</b/.x) '<p>'</SCRIPT ><style>a>b</style><title>a&amp;<b></title>"),
        "<script>[if (a</b/.x) '<p>']</script><style>[a>b]</style><title>[a&<b>]</title>");
    MT_SAME(tokens("<a href=x/y?a=1&copy=2&amp;b>"), "<a href=x/y?a=1&copy=2&b>");
    MT_SAME(tokens("<a b=c b=d"), "");
    MT_SAME(tokens("x<!-- open"), "[x]# open#");
    MT_SAME(tokens("a\r\nb\rc"), "[a\nb\nc]");
}

MT_TEST(html_decodes_entities) {
    MT_SAME(tokens("&copy &copy; &notit; &hellip;&#1078;&#x44F;&#150;&#0;&unknown; &amp"), "[© © ¬it; …жя–\xEF\xBF\xBD&unknown; &]");
    MT_SAME(tokens("&NotEqualTilde;&nbsp;&CounterClockwiseContourIntegral;"), "[≂̸\xC2\xA0∳]");
}

MT_TEST(html_builds_tree_for_unclosed_tags) {
    MT_SAME(rebuilt("<ul><li>1<li>2<ul><li>3</ul><li>4</ul>"), "<ul><li>1</li><li>2<ul><li>3</li></ul></li><li>4</li></ul>");
    MT_SAME(rebuilt("<p>a<p>b<div>c</div>d"), "<p>a</p><p>b</p><div>c</div>d");
    MT_SAME(rebuilt("<dl><dt>a<dd>b<dt>c</dl>"), "<dl><dt>a</dt><dd>b</dd><dt>c</dt></dl>");
    MT_SAME(rebuilt("<table><tr><td>1<td>2<tr><th>3</table>x"),
        "<table><tbody><tr><td>1</td><td>2</td></tr><tr><th>3</th></tr></tbody></table>x");
    MT_SAME(rebuilt("<table><caption>c<col><tr><td><table><tr><td>in</table>out</table>"),
        "<table><caption>c</caption><colgroup><col></colgroup><tbody><tr><td><table><tbody><tr><td>in</td></tr></tbody></table>out</td></tr></tbody></table>");
    MT_SAME(rebuilt("<table><tr>lost<b>x</b><td>cell</table>"), "lost<b>x</b><table><tbody><tr><td>cell</td></tr></tbody></table>");
    MT_SAME(rebuilt("<td>a</td><tr>b"), "ab");
    MT_SAME(rebuilt("<select><option>1<option>2</select>"), "<select><option>1</option><option>2</option></select>");
    MT_SAME(rebuilt("<h1>a<h2>b</h1>c"), "<h1>a</h1><h2>b</h2>c");
    MT_SAME(rebuilt("<pre>\n\nx</pre>"), "<pre>\n\nx</pre>");
}

MT_TEST(html_repairs_misnested_formatting) {
    MT_SAME(rebuilt("<b>1<i>2</b>3</i>4"), "<b>1<i>2</i></b><i>3</i>4");
    MT_SAME(rebuilt("<b><p>x</b>y</p>z"), "<b></b><p><b>x</b>y</p>z");
    MT_SAME(rebuilt("<p><b>x<p>y</b>z"), "<p><b>x</b></p><p><b>y</b>z</p>");
    MT_SAME(rebuilt("<a href=1>x<a href=2>y"), "<a href=\"1\">x</a><a href=\"2\">y</a>");
    MT_SAME(rebuilt("<table><tr><td><b>x</td><td>y</table>z"), "<table><tbody><tr><td><b>x</b></td><td>y</td></tr></tbody></table>z");
    MT_SAME(rebuilt("<div><span>x</div>y</span>"), "<div><span>x</span></div>y");
    MT_SAME(rebuilt("</div></p>x<svg><path d='M0'/><circle r=1></svg>y"), "x<svg><path d=\"M0\"></path><circle r=\"1\"></circle></svg>y");
}

MT_TEST(html_builds_documents) {
    const HtmlNode page = ok(parseHtml("<!doctype html><html lang=ru><title>T</title><meta charset=utf-8><p>x<body class=c>y"));
    MT_SAME(writeHtml(page), "<!DOCTYPE html>\n<html lang=\"ru\"><head><title>T</title><meta charset=\"utf-8\"></head><body class=\"c\"><p>xy</p></body></html>");
    MT_SAME(page.find("title")->textContent(), "T");
    MT_CHECK(!page.find("table"));
    MT_SAME(writeHtml(ok(parseHtml(""))), "<html><head></head><body></body></html>");
    std::string deep;
    for (int level = 0; level < 100000; ++level) deep += "<div>";
    MT_CHECK(parseHtml(deep + "x"));
    MT_SAME(failure(parseHtml("<p>x", {.maxBytes = 2})), "too_large");
}

MT_TEST(html_decodes_pages) {
    const std::string body = "<p>Привет, это страница";
    const auto page = [&](std::string_view head, Encoding encoding) { return ok(encodeText(std::string(head) + body, encoding)).bytes; };
    MT_CHECK(ok(decodeHtml(page("<meta charset=windows-1251>", Encoding::Windows1251))).utf8.ends_with(body));
    MT_CHECK(ok(decodeHtml(page("<meta http-equiv=Content-Type content='text/html; charset=koi8-r'>", Encoding::Koi8R))).utf8.ends_with(body));
    MT_CHECK(ok(decodeHtml(page("<?xml version='1.0' encoding='cp866'?>", Encoding::Cp866))).utf8.ends_with(body));
    MT_CHECK(ok(decodeHtml(page("<meta charset=utf-8>", Encoding::Windows1251))).utf8.ends_with(body));
    MT_CHECK(ok(decodeHtml(page("<meta charset=windows-1251>", Encoding::Utf8))).utf8.ends_with(body));
    MT_CHECK(ok(decodeHtml(page("", Encoding::Utf16Le))).utf8.ends_with(body));
}

MT_TEST(html_decodes_additional_declared_encodings) {
    MT_CHECK(ok(decodeHtml(asBytes("<meta charset=ISO-8859-5><p>\xB6\xD0"))).utf8.ends_with("<p>\u0416\u0430"));
    MT_CHECK(ok(decodeHtml(asBytes("<meta charset=windows-1250><p>\xC3\xA9\xC3\xA9"))).utf8.ends_with("<p>\u0102\u00A9\u0102\u00A9"));
    MT_CHECK(ok(decodeHtml(asBytes("<meta http-equiv=Content-Type content='text/html; charset=koi8-u'><p>\xBD\xB7"))).utf8.ends_with("<p>\u0490\u0407"));
}

MT_TEST(html_extracts_text) {
    MT_SAME(plain("<title>t</title><h1>Head</h1><p>One\n two&nbsp;<b>three</b>.</p><p>Four<br>five</p><script>x</script>"),
        "Head\n\nOne two three.\n\nFour\nfive");
    MT_SAME(plain("<p>List:</p><ul><li>a<li><p>b</p><ol start=3><li>c<li>d</ol><li>e</ul>after"), "List:\n\n- a\n- b\n  3. c\n  4. d\n- e\n\nafter");
    MT_SAME(plain("<table><caption>Cap</caption><tr><th>A<th>B<tr><td>1<br>2<td><p>x</p><p>y</p></table>"), "Cap\nA\tB\n1 2\tx y");
    MT_SAME(plain("<table><tr><td><p>left</p><table><tr><td>1<td>2</table><td>right</table>"), "left\n\n1\t2\n\nright");
    MT_SAME(plain("<pre>a\n  b\n\nc\n</pre>d"), "a\n  b\n\nc\n\nd");
    MT_SAME(plain("a<div>b</div><div>c</div> <span hidden>no</span><i style='display: none'>no</i>d"), "a\nb\nc\nd");
    MT_SAME(plain("<a href='http://x/'>link</a> <img alt=pic>", {.linkTargets = true, .imageDescriptions = true}), "link (http://x/) [pic]");
    MT_SAME(plain("<p> </p>"), "");
    MT_SAME(plain("<q>a</q> b"), "\"a\" b");
}

MT_TEST(html_sanitizer_drops_active_content) {
    MT_SAME(clean("a<script>alert(1)</script><p onclick=x() class=c>b</p><iframe src=x></iframe><object data=x>o</object>"), "a<p class=\"c\">b</p>");
    MT_SAME(clean("<a href='java\nscript:x'>1</a><a href=' JAVASCRIPT&colon;x'>2</a><a href='data:text/html,x'>3</a><a href='https://x/'>4</a><a href=#f>5</a>"),
        "<a>1</a><a>2</a><a>3</a><a href=\"https://x/\">4</a><a href=\"#f\">5</a>");
    MT_SAME(clean("<img src=http://x/a.png><img src='//x/a'><img src='\\\\srv\\a'><img src='file:///c:/a'><img src=a.png><img src='data:image/png;base64,AA=='>"
        "<img src='data:text/html,x' srcset='http://x 2x' onerror=x>"),
        "<img><img><img><img><img src=\"a.png\"><img src=\"data:image/png;base64,AA==\"><img>");
    MT_SAME(clean("<img src=http://x/a.png><img src=b.png>", {.externalResources = true, .relativeResources = false}), "<img src=\"http://x/a.png\"><img>");
    MT_SAME(clean("<form action=x><input name=a><input type=checkbox checked><button>b</button></form><link rel=stylesheet href=x><base href=x><meta http-equiv=refresh>"),
        "<input type=\"checkbox\" checked=\"\" disabled=\"\">b");
    MT_SAME(clean("<svg onload=x viewbox='0 0 1 1'><script>x</script><path d=M0 fill='url(http://x)'/><use href='http://x#a'/><use href='#a'/><foreignobject><p>q</p></foreignobject></svg>"),
        "<svg viewbox=\"0 0 1 1\"><path d=\"M0\" fill=\"none\"></path><use></use><use href=\"#a\"></use></svg><p>q</p>");
    MT_SAME(clean("<custom>x</custom><noscript><img src=http://x></noscript><!-- c -->"), "x<img>");
    const SanitizedHtml report = ok(sanitizeHtml(fragment("<script></script><img src=http://x><p onclick=1>")));
    MT_CHECK(report.removedElements == 1 && report.blockedResources == 1 && report.removedAttributes == 1);
    MT_CHECK(writeHtml(ok(sanitizeHtml(ok(parseHtml("<title>t</title><meta charset=windows-1251>x")))).document).starts_with("<html><head><meta charset=\"utf-8\"><title>t</title></head>"));
}

MT_TEST(html_sanitizer_cleans_styles) {
    const auto style = [](std::string_view css, const HtmlSanitizeOptions& options = {}) {
        const std::string html = clean("<style>" + std::string(css) + "</style>", options);
        return html.size() > 15 ? html.substr(7, html.size() - 15) : html;
    };
    MT_SAME(style("p > a { color: red; width: 10px }"), "p > a { color: red; width: 10px }");
    MT_SAME(style("@import 'http://x'; a{}"), " a{}");
    MT_SAME(style("@\\69mport url(http://x); a{}"), " a{}");
    MT_SAME(style("a{background:url(http://x/a.png)}"), "a{background:none}");
    MT_SAME(style("a{background:u\\72 l( 'http://x' )}"), "a{background:none}");
    MT_SAME(style("a{background:url(a.png)}"), "a{background:url(\"a.png\")}");
    MT_SAME(style("a{width:expression(alert(1));background:image-set('http://x' 1x)}"), "a{width:none;background:none}");
    MT_SAME(style("a{}</sty/**/le><script>"), "a{}/sty le>script>");
    MT_SAME(style("a{content:'<\\/style>'}"), "a{content:\"\\3c /style\\3e \"}");
    MT_SAME(style("a{}", {.styles = false}), "");
    MT_SAME(clean("<p style=\"background:url('http://x')\">"), "<p style=\"background:none\"></p>");
    MT_SAME(clean("<p style='x'>", {.styles = false}), "<p></p>");
}

MT_TEST(fuzz_html) {
    const std::vector<std::string> seeds{
        "<!DOCTYPE html><html><head><title>x</title><style>a{b:url(c)}</style></head><body><p>a<b>c<i>d</b>e<table><tr><td>1<td>2</table><ul><li>x<ul><li>y</ul></ul>",
        "<div><a href='http://x'>1<a href=2><span><p>x</span></a></div><svg><path/><p>z</svg><select><option>1</select>&amp;&#65;&copy",
        "<table><b><tr><i><td><button><form><li><dd></table><pre>\nx</pre><textarea></textarea><!-- a --><h1><h2></h1>"};
    Random random(5001);
    for (unsigned round = 0; round < fuzzRounds(25000); ++round) {
        const std::string& seed = seeds[random.below(3)];
        Bytes bytes(seed.begin(), seed.end());
        mutate(bytes, random);
        const std::string html = ok(decodeHtml(bytes)).utf8;
        const HtmlNode tree = ok(parseHtml(html, {.fragment = random.below(2) != 0}));
        static_cast<void>(htmlToText(tree));
        const std::string safe = writeHtml(ok(sanitizeHtml(tree)).document);
        MT_CHECK(safe.find("<script") == std::string::npos && safe.find("url(http") == std::string::npos);
        const std::string again = writeHtml(ok(sanitizeHtml(ok(parseHtml(safe)))).document);
        MT_CHECK(again.find("<script") == std::string::npos);
    }
}

MT_TEST(speed_html) {
    std::string page = "<!DOCTYPE html><html><body>";
    while (page.size() < (fuzzRounds(20) == 20 ? 10000000u : 500000u)) {
        page += "<div class=\"item\"><h2>Заголовок</h2><p>Text with <b>bold</b> and <a href=\"/link?a=1&amp;b=2\">link</a>.</p><ul><li>one<li>two</ul></div>\n";
    }
    HtmlNode tree;
    const double parse = measureMegabytesPerSecond(page.size(), [&] { tree = ok(parseHtml(page)); }, 3);
    const double text = measureMegabytesPerSecond(page.size(), [&] { MT_CHECK(!htmlToText(tree).empty()); }, 3);
    std::printf("SPEED html parse %.0f MB/s, text %.0f MB/s\n", parse, text);
    std::string hostile;
    for (int count = 0; count < 50000; ++count) hostile += "<b><p><i>x</b><a><table>";
    MT_CHECK(parseHtml(hostile));
    hostile.clear();
    for (int count = 0; count < 200000; ++count) hostile += "<!--<a <b x='";
    MT_CHECK(parseHtml(hostile));
}
