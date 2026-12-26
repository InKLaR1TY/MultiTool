#include "formats/markdown.h"

#include "support.h"

#include <windows.h>

#include <cstdio>

using namespace mt::formats;
using namespace mt::formats::test;

namespace {

std::string html(std::string_view markdown, const MarkdownOptions& options = {}) {
    std::string result = ok(markdownToHtml(markdown, options));
    if (result.ends_with('\n')) result.pop_back();
    return result;
}

std::string markdown(std::string_view html) {
    std::string result = ok(htmlToMarkdown(html));
    if (result.ends_with('\n')) result.pop_back();
    return result;
}

std::string repeated(std::string_view part, std::size_t count) {
    std::string result;
    for (std::size_t index = 0; index < count; ++index) result += part;
    return result;
}

std::string withoutBlankLines(std::string text) {
    for (std::size_t mark = text.find("\n\n"); mark != text.npos; mark = text.find("\n\n", mark)) text.erase(mark, 1);
    while (text.ends_with('\n')) text.pop_back();
    return text;
}

}

MT_TEST(markdown_matches_other_program) {
    const std::string cases = fixtureText(L"markdown.cases");
    MarkdownOptions options;
    options.rawHtml = RawHtml::Keep;
    options.taskLists = options.footnotes = options.autolinks = false;
    std::size_t count = 0;
    for (std::size_t position = 0; position < cases.size(); ++count) {
        const std::size_t middle = cases.find('\x1e', position);
        const std::size_t end = cases.find('\x1e', middle + 1);
        const std::string source = cases.substr(position, middle - position);
        if (!same(withoutBlankLines(html(source, options)), withoutBlankLines(cases.substr(middle + 1, end - middle - 1)))) {
            std::cerr << "source {" << source << "}\n";
            MT_CHECK(false);
        }
        position = end + 1;
    }
    MT_CHECK(count > 500);
}

MT_TEST(markdown_blocks) {
    MT_SAME(html("# Заголовок\n\nТекст *курсив* и **жирный**\nвторая строка  \nтретья\n***\nПод\n==="),
        "<h1>Заголовок</h1>\n<p>Текст <em>курсив</em> и <strong>жирный</strong>\nвторая строка<br>\nтретья</p>\n<hr>\n<h1>Под</h1>");
    MT_SAME(html("- a\n- b\n\n  c\n1. d"), "<ul>\n<li>\n<p>a</p>\n</li>\n<li>\n<p>b</p>\n<p>c</p>\n</li>\n</ul>\n<ol>\n<li>d</li>\n</ol>");
    MT_SAME(html("```cpp title\nint x = a < b;\n\n```\n    code"), "<pre><code class=\"language-cpp\">int x = a &lt; b;\n\n</code></pre>\n<pre><code>code\n</code></pre>");
    MT_SAME(html("\xEF\xBB\xBF# x\r\ny\rz"), "<h1>x</h1>\n<p>y\nz</p>");
    MT_SAME(html(std::string_view("a\0b", 3)), "<p>a\xEF\xBF\xBD" "b</p>");
    MT_SAME(html(""), "");
}

MT_TEST(markdown_tables) {
    MT_SAME(html("Имя | Цена\n:-- | --:\n`a\\|b` | **5**\nx\n\nend"),
        "<table>\n<thead>\n<tr>\n<th align=\"left\">Имя</th>\n<th align=\"right\">Цена</th>\n</tr>\n</thead>\n<tbody>\n"
        "<tr>\n<td align=\"left\"><code>a|b</code></td>\n<td align=\"right\"><strong>5</strong></td>\n</tr>\n"
        "<tr>\n<td align=\"left\">x</td>\n<td align=\"right\"></td>\n</tr>\n</tbody>\n</table>\n<p>end</p>");
    MT_SAME(html("text\n| a |\n|---|"), "<p>text</p>\n<table>\n<thead>\n<tr>\n<th>a</th>\n</tr>\n</thead>\n</table>");
    MT_SAME(html("a | b\n--- | --- | ---"), "<p>a | b\n--- | --- | ---</p>");
    MarkdownOptions options;
    options.tables = false;
    MT_SAME(html("a | b\n- | -", options), "<p>a | b</p>\n<ul>\n<li>| -</li>\n</ul>");
}

MT_TEST(markdown_extensions) {
    MT_SAME(html("- [ ] todo\n- [x] *done*\n- [y] no"), "<ul>\n<li><input type=\"checkbox\" disabled=\"\"> todo</li>\n"
        "<li><input type=\"checkbox\" checked=\"\" disabled=\"\"> <em>done</em></li>\n<li>[y] no</li>\n</ul>");
    MT_SAME(html("~~one~~ ~two~ ~~~three~~~ a~b"), "<p><del>one</del> <del>two</del> ~~~three~~~ a~b</p>");
    MT_SAME(html("See https://example.com/a_b_(c)?x=1&y=2. Or www.site.ru, «http://я.рф» and me@example.com!"),
        "<p>See <a href=\"https://example.com/a_b_(c)?x=1&amp;y=2\">https://example.com/a_b_(c)?x=1&amp;y=2</a>. "
        "Or <a href=\"http://www.site.ru\">www.site.ru</a>, «<a href=\"http://%D1%8F.%D1%80%D1%84\">http://я.рф</a>» and <a href=\"mailto:me@example.com\">me@example.com</a>!</p>");
    MT_SAME(html("[http://a.b](http://c.d) `http://e.f` xhttp://g.h"), "<p><a href=\"http://c.d\">http://a.b</a> <code>http://e.f</code> xhttp://g.h</p>");
}

MT_TEST(markdown_footnotes) {
    MT_SAME(html("One[^a] two[^Б] again[^a] none[^c].\n\n[^б]: Second\n[^a]: First\n    more\n\n    - list\n[^unused]: x\n"),
        "<p>One<sup><a href=\"#fn-1\" id=\"fnref-1\">1</a></sup> two<sup><a href=\"#fn-2\" id=\"fnref-2\">2</a></sup> again<sup>"
        "<a href=\"#fn-1\" id=\"fnref-1-2\">1</a></sup> none[^c].</p>\n<section class=\"footnotes\">\n<ol>\n<li id=\"fn-1\">\n<p>First\nmore</p>\n<ul>\n<li>list</li>\n</ul>\n"
        "<a href=\"#fnref-1\">↩</a> <a href=\"#fnref-1-2\">↩</a>\n</li>\n<li id=\"fn-2\">\n<p>Second <a href=\"#fnref-2\">↩</a></p>\n</li>\n</ol>\n</section>");
    MT_SAME(html("a[^1]\n\n[^1]: self[^1]"), "<p>a<sup><a href=\"#fn-1\" id=\"fnref-1\">1</a></sup></p>\n<section class=\"footnotes\">\n<ol>\n<li id=\"fn-1\">\n"
        "<p>self<sup><a href=\"#fn-1\" id=\"fnref-1-2\">1</a></sup> <a href=\"#fnref-1\">↩</a> <a href=\"#fnref-1-2\">↩</a></p>\n</li>\n</ol>\n</section>");
}

MT_TEST(markdown_is_safe_by_default) {
    MT_SAME(html("[a](javascript:alert(1)) ![b](vbscript:x) [c](data:text/html,x) ![d](data:image/png;base64,AA==) <javascript:x>"),
        "<p><a>a</a> <img alt=\"b\"> <a>c</a> <img src=\"data:image/png;base64,AA==\" alt=\"d\"> <a>javascript:x</a></p>");
    MarkdownOptions images;
    images.externalImages = true;
    MT_SAME(html("a <b onclick=x>b</b><script>c</script>\n\n<iframe src=x></iframe>\n\n![i](http://x/i.png)", images),
        "<p>a <b>b</b></p>\n\n<p><img src=\"http://x/i.png\" alt=\"i\"></p>");
    MT_SAME(html("a <b onclick=x>b</b><script>c</script>\n\n<iframe src=x></iframe>\n\n![i](http://x/i.png)"),
        "<p>a <b>b</b></p>\n\n<p><img alt=\"i\"></p>");
    MarkdownOptions options;
    options.rawHtml = RawHtml::Escape;
    MT_SAME(html("a <b>b</b>\n\n<div>", options), "<p>a &lt;b&gt;b&lt;/b&gt;</p>\n&lt;div&gt;");
    options.rawHtml = RawHtml::Keep;
    MT_SAME(html("a <b onclick=x>b</b> [a](javascript:x)", options), "<p>a <b onclick=x>b</b> <a href=\"javascript:x\">a</a></p>");
    options.maxBytes = 3;
    MT_SAME(failure(markdownToHtml("four", options)), "too_large");
    std::stop_source source;
    source.request_stop();
    options = {};
    options.stop = source.get_token();
    MT_SAME(failure(markdownToHtml("text", options)), "cancelled");
}

MT_TEST(html_becomes_markdown) {
    MT_SAME(markdown("<h1>Head <i>line</i></h1><p>One\n<b>two </b>three<br>four &lt;x&gt; *no* snake_case _x_</p>"),
        "# Head *line*\n\nOne **two** three\\\nfour \\<x> \\*no\\* snake_case \\_x\\_");
    MT_SAME(markdown("<ul><li>a<li>b<ol start=3><li>c<li><p>d</p><p>e</p></ol><li><input type=checkbox checked>f</ul><ul><li>g</ul>"),
        "- a\n- b\n  3. c\n\n  4. d\n\n     e\n- [x] f\n\n* g");
    MT_SAME(markdown("<pre><code class='language-js'>a\n```\nb\n</code></pre><blockquote><p>q</p><p>r</p></blockquote><hr>"), "````js\na\n```\nb\n````\n\n> q\n>\n> r\n\n---");
    MT_SAME(markdown("<a href='http://x/a b' title='t \"q\"'>text</a> <a href=http://y>http://y</a> <img src=i.png alt='a]b'><code>a`b</code>"),
        "[text](<http://x/a b> \"t \\\"q\\\"\") <http://y> ![a\\]b](i.png)``a`b``");
    MT_SAME(markdown("<table><tr><th>A|B<th align=right>C<tr><td>1<br>2<td><b>3</b></table>"), "| A\\|B | C |\n| --- | ---: |\n| 1<br>2 | **3** |");
    MT_SAME(markdown("<p>1. x</p><p># y</p><p>- z</p><p>+7 999</p><p>2024</p><div>a<div>b</div>c</div>"), "1\\. x\n\n\\# y\n\n\\- z\n\n+7 999\n\n2024\n\na\n\nb\n\nc");
    MT_SAME(markdown("a<b>«b»</b>c <i>x</i><i>y</i> H<sub>2</sub>O<script>z</script><b> </b>"), "a**«b»**c *x*<em>y</em> H<sub>2</sub>O");
    MT_SAME(markdown("слово<b>(x)</b>слово"), "слово<strong>(x)</strong>слово");
    MT_SAME(markdown(""), "");
}

MT_TEST(markdown_round_trips) {
    for (const std::string_view source : {
            "# Title\n\nText with **bold**, *italic*, ~~old~~, `code` and [link](http://x.y/z \"t\").\n\n- one\n- two\n  1. a\n  2. b\n- three\n\n> quote\n>\n> - x\n\n```py\nx = 1\n\ny\n```\n\n"
            "| A | B |\n| :--- | :---: |\n| 1 | 2 |\n\n---\n\nПоследняя строка\\\nперенос\n",
            "Note[^1] and[^2].\n\n[^1]: First\n\n    more\n\n[^2]: Second\n",
            "- [ ] a\n- [x] b\n\n![pic](a.png \"t\")\n"}) {
        MT_SAME(ok(htmlToMarkdown(ok(markdownToHtml(source)))), source);
    }
    const std::string cases = fixtureText(L"markdown.cases");
    std::size_t total = 0;
    std::size_t kept = 0;
    for (std::size_t position = 0; position < cases.size(); ++total) {
        const std::size_t middle = cases.find('\x1e', position);
        const std::string first = ok(markdownToHtml(cases.substr(position, middle - position)));
        const std::string text = htmlToText(ok(parseHtml(first)));
        const std::string back = ok(htmlToMarkdown(first));
        const std::string again = htmlToText(ok(parseHtml(ok(markdownToHtml(back)))));
        if (withoutBlankLines(text) == withoutBlankLines(again)) ++kept;
        position = cases.find('\x1e', middle + 1) + 1;
    }
    std::printf("INFO text kept through html and back: %zu of %zu\n", kept, total);
    MT_CHECK(kept * 100 >= total * 95);
}

MT_TEST(markdown_survives_hostile_input) {
    for (const std::string& source : {repeated("[", 200000), repeated("![", 100000), repeated("*a", 100000), repeated("**a _b ", 50000), repeated("`a``", 60000),
            repeated("> ", 50000), repeated("- ", 50000), repeated("<!--", 60000), repeated("<a b='", 60000), repeated("<?", 100000), repeated("[a](", 60000),
            repeated("[a](<b", 60000), repeated("&", 200000), repeated("~~a ", 60000), repeated("a@", 100000), repeated("http://a.b(", 30000),
            repeated("[a]: b\n", 50000), repeated("|a", 100000) + "\n" + repeated("|-", 100000), repeated("a|b\n-|-\n", 20000), repeated("- a\n\n", 30000),
            repeated("[^a]: x\n", 30000), repeated("x[^a]", 50000) + "\n\n[^a]: y", repeated(" ", 200000) + "a", repeated("a\n", 100000) + "===", repeated("*_~", 60000),
            repeated("[a][", 60000), repeated("  - a\n", 1000) + repeated("\t", 100000), repeated("a  ", 100000)}) {
        const auto start = GetTickCount64();
        const std::string result = ok(markdownToHtml(source));
        static_cast<void>(ok(htmlToMarkdown(result)));
        const auto spent = GetTickCount64() - start;
        if (spent > 1000) std::cerr << "slow " << spent << " ms: " << source.substr(0, 20) << '\n';
        MT_CHECK(spent < 20000);
    }
    std::string notes;
    for (int index = 0; index < 20000; ++index) notes += "[^" + std::to_string(index) + "] ";
    for (int index = 0; index < 20000; ++index) notes += "\n\n[^" + std::to_string(index) + "]: x";
    MT_CHECK(html(notes).find("fn-20000") != std::string::npos);
    MT_CHECK(html("[a]: " + repeated("x", 50000) + "\n\n" + repeated("[a] ", 50000)).size() < 1000000);
    MT_CHECK(html(repeated("a|", 900) + "\n" + repeated("-|", 900) + "\n" + repeated("x\n", 50000)).size() < 10000000);
}

MT_TEST(fuzz_markdown) {
    const std::vector<std::string> seeds{
        "# T\n\n*a **b** c* `d` [e](f \"g\") ![h](i)\n\n- j\n  - k\n\n1. l\n\n> m\n\n```\nn\n```\n",
        "|a|b|\n|-|:-:|\n|1|~~2~~|\n\n[^1]: note\n\ntext[^1] http://x.y <b>z</b>\n\n<div>\n*x*\n</div>\n\n[r]: <u> 't'\n[r] [r][] &amp; \\*",
        "- [ ] a\n- [x] b\n\n\tc\n***\nd\n---\n<!-- e -->\n~~~f\ng\n~~~\n<script>h</script>\n"};
    Random random(6001);
    for (unsigned round = 0; round < fuzzRounds(25000); ++round) {
        const std::string& seed = seeds[random.below(3)];
        Bytes bytes(seed.begin(), seed.end());
        mutate(bytes, random);
        const std::string source(asText(bytes));
        const std::string safe = ok(markdownToHtml(source));
        MT_CHECK(safe.find("<script") == std::string::npos);
        static_cast<void>(ok(markdownToHtml(ok(htmlToMarkdown(source)))));
    }
}

MT_TEST(speed_markdown) {
    std::string source;
    while (source.size() < (fuzzRounds(20) == 20 ? 10000000u : 500000u)) {
        source += "## Заголовок раздела\n\nТекст с **жирным**, *курсивом*, `кодом` и [ссылкой](http://example.com/a).\nPlain English line here.\n\n- one\n- two\n\n| a | b |\n|---|---|\n| 1 | 2 |\n\n";
    }
    std::string result;
    const double there = measureMegabytesPerSecond(source.size(), [&] { result = ok(markdownToHtml(source)); }, 3);
    const double back = measureMegabytesPerSecond(result.size(), [&] { MT_CHECK(!ok(htmlToMarkdown(result)).empty()); }, 3);
    std::printf("SPEED markdown to html %.0f MB/s, html to markdown %.0f MB/s\n", there, back);
}
