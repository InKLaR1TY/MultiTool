#include "text/text.h"
#include "test.h"

#include <algorithm>
#include <chrono>

namespace {

const mt::ActionRegistry& registry() {
    static const auto actions = [] {
        mt::ActionRegistry result;
        mt::registerTextActions(result);
        return result;
    }();
    return actions;
}

mt::ActionResult run(std::string_view id, std::string input, mt::Json params = {}) {
    return registry().run("text." + std::string(id), {mt::ContextKind::Text, std::move(input), {}, nullptr}, params);
}

void expect(std::string_view id, std::string input, std::string_view expected, mt::Json params = {}) {
    const auto result = run(id, std::move(input), std::move(params));
    MT_CHECK(result.ok);
    MT_EQ(result.text, expected);
}

void answer(std::string_view input, std::string_view value, std::string_view unit = {}) {
    const auto result = mt::quickAnswer(input);
    MT_CHECK(result.has_value());
    if (!result) return;
    MT_EQ(result->errorKey, "");
    MT_EQ(result->value, value);
    MT_EQ(result->unitKey, unit);
}

void answerError(std::string_view input, std::string_view key) {
    const auto result = mt::quickAnswer(input);
    MT_CHECK(result.has_value());
    if (result) MT_EQ(result->errorKey, key);
}

}

MT_TEST(text_registers_all_actions) {
    constexpr std::string_view ids[] = {
        "layout", "upper", "lower", "title", "sentence", "invert", "camel", "snake", "kebab", "translit",
        "slug", "trim", "join_lines", "typography", "plain_paste", "sort", "unique", "reverse", "number",
        "extract_urls", "extract_emails", "extract_phones", "extract_numbers", "count", "diff", "regex_test",
        "number_words", "money_words", "lorem", "search_web"
    };
    MT_EQ(registry().forContext({}).size(), std::size(ids));
    for (const auto suffix : ids) {
        const auto id = "text." + std::string(suffix);
        const auto* info = registry().find(id);
        MT_CHECK(info);
        if (!info) continue;
        MT_EQ(info->host, "palette");
        MT_EQ(info->icon, id);
        MT_CHECK(!info->keywords.empty());
    }
    MT_CHECK(registry().run("text.lorem", {}, {}).ok);
    MT_EQ(registry().run("text.upper", {}, {}).errorKey, "error.action.context");
}

MT_TEST(text_layout_in_both_directions) {
    MT_EQ(mt::fixLayout("ghbdtn"), "привет");
    MT_EQ(mt::fixLayout("руддщ"), "hello");
    MT_EQ(mt::fixLayout("Ghbdtn? rfr ltkf&"), "Привет, как дела?");
    MT_EQ(mt::fixLayout("ghbdtn руддщ 42 😀\r\nЁ"), "привет hello 42 😀\r\n~");
    MT_EQ(mt::fixLayout("ghbdtn?руддщ"), "привет,hello");
    MT_EQ(mt::fixLayout(mt::fixLayout("Ё")), "Ё");
    MT_EQ(mt::fixLayout("123,456 78.9"), "123,456 78.9");
    MT_EQ(mt::fixLayout("rjyd"), "конв");
    for (const std::string_view input : {"Ghbdtn? rfr ltkf&", "Привет, как дела?", "руддщ 123", "Hello, world!"}) {
        MT_EQ(mt::fixLayout(mt::fixLayout(input)), input);
    }
    expect("layout", "ghbdtn", "привет");
}

MT_TEST(text_case_preserves_emoji_and_crlf) {
    expect("upper", "привет Ёж 😀\r\nhello", "ПРИВЕТ ЁЖ 😀\r\nHELLO");
    expect("lower", "ПРИВЕТ ЁЖ 😀\r\nHELLO", "привет ёж 😀\r\nhello");
    expect("invert", "ПрИвЕт Ёж 😀\r\nHeLLo", "пРиВеТ ёЖ 😀\r\nhEllO");
    expect("title", "пРИВЕТ 😀 еЖ\r\nhELLO wORLD", "Привет 😀 Еж\r\nHello World");
    expect("sentence", "пРИВЕТ, МИР! 😀 кАК ДЕЛА?\r\nhELLO", "Привет, мир! 😀 Как дела?\r\nHello");
    expect("camel", "ПрИвет 😀\r\nHTMLParser", "прИвет😀HtmlParser");
    expect("snake", "Привет 😀\r\nHTMLParser", "привет_😀_html_parser");
    expect("kebab", "Привет 😀\r\nHTMLParser", "привет-😀-html-parser");
    MT_EQ(run("upper", std::string(1, '\xff')).errorKey, "error.text.encoding");
}

MT_TEST(text_transliteration_and_cleanup) {
    expect("translit", "Ёж, щука, подъезд 😀\r\n", "Ëž, ŝuka, podʺezd 😀\r\n");
    expect("translit", "Ёж и ЩУКА", "Yozh i SHCHUKA", mt::Json::Object{{"mode", "links"}});
    expect("slug", "  Ёж и ЩУКА 😀! 42  ", "yozh-i-shchuka-42");
    expect("trim", " \tёж  😀 \r\n  мир \r\n\r\n\r\n конец \r\n", "ёж 😀\r\nмир\r\n\r\nконец");
    expect("join_lines", "бумаж-\r\nный 😀 текст\r\nиз PDF\r\n\r\nНовый абзац", "бумажный 😀 текст из PDF\r\n\r\nНовый абзац");
    expect("join_lines", "бумаж\u00ad\r\nный", "бумажный");
    expect("typography", "В саду \"ёж\" -- и кот 😀\r\n", "В\u00a0саду «ёж»\u00a0— и\u00a0кот 😀\r\n");
    expect("plain_paste", "ёж 😀\r\n", "ёж 😀\r\n");
}

MT_TEST(text_line_actions_keep_crlf) {
    const std::string input = "ёж 😀\r\nБор\r\nёж 😀\r\nель\r\n";
    expect("sort", input, "Бор\r\nель\r\nёж 😀\r\nёж 😀\r\n");
    expect("unique", input, "ёж 😀\r\nБор\r\nель\r\n");
    expect("reverse", input, "ель\r\nёж 😀\r\nБор\r\nёж 😀\r\n");
    expect("number", input, "1. ёж 😀\r\n2. Бор\r\n3. ёж 😀\r\n4. ель\r\n");
    for (const auto id : {"sort", "unique", "reverse", "number", "trim", "join_lines"}) expect(id, "", "");
    expect("reverse", "один\rдва", "два\rодин");
    expect("number", "\r\n", "1. \r\n");
}

MT_TEST(text_extracts_values) {
    expect("extract_urls", "См. (https://пример.рф/ёж?q=1), HTTP://example.org/a(b).",
        "https://пример.рф/ёж?q=1\r\nHTTP://example.org/a(b)");
    expect("extract_emails", "Почта a+b@example.org и user@sub.example.com.", "a+b@example.org\r\nuser@sub.example.com");
    expect("extract_phones", "Тел. +7 (999) 123-45-67; 12345; 8 900 123 45 67.", "+7 (999) 123-45-67\r\n8 900 123 45 67");
    expect("extract_numbers", "Цена −12,5 ₽, 6.2e3 и +42.", "−12,5\r\n6.2e3\r\n+42");
    expect("extract_urls", "нет ссылок", "");
}

MT_TEST(text_counts_unicode_and_compares_lines) {
    const auto result = run("count", "Ёж 😀\r\nкот\r\n\r\nМир");
    MT_CHECK(result.ok);
    const auto stats = mt::parseJson(result.text);
    MT_CHECK(stats.has_value());
    if (stats) {
        MT_EQ((*stats)["characters"].asInt(), 16);
        MT_EQ((*stats)["nonSpace"].asInt(), 9);
        MT_EQ((*stats)["words"].asInt(), 3);
        MT_EQ((*stats)["lines"].asInt(), 4);
        MT_EQ((*stats)["paragraphs"].asInt(), 2);
    }
    expect("diff", "Ёж\r\nкот\r\n😀", "  Ёж\r\n- кот\r\n+ пёс\r\n  😀", mt::Json::Object{{"other", "Ёж\nпёс\n😀"}});
    expect("diff", "ёж", "- ёж", mt::Json::Object{{"other", ""}});
    expect("diff", "ёж", "", mt::Json::Object{{"other", "ёж"}});
    expect("diff", "ёж", "  ёж\r\n+ ", mt::Json::Object{{"other", "ёж\n"}});
    MT_EQ(run("diff", "ёж").errorKey, "error.action.params");
}

MT_TEST(text_regex_uses_pattern_param) {
    expect("regex_test", "кот 42\r\nкот 43", "кот 42\r\nкот 43", mt::Json::Object{{"pattern", R"(кот \d+)"}});
    expect("regex_test", "ёж 😀", "😀", mt::Json::Object{{"pattern", "😀"}});
    expect("regex_test", "abc", "", mt::Json::Object{{"pattern", "[0-9]+"}});
    expect("regex_test", "abc", "\"\"", mt::Json::Object{{"pattern", "^"}});
    MT_EQ(run("regex_test", "x", mt::Json::Object{{"pattern", "["}}).errorKey, "error.text.regex");
    MT_EQ(run("regex_test", "x").errorKey, "error.action.params");
    MT_EQ(run("regex_test", "x", mt::Json::Object{{"pattern", std::string(513, 'x')}}).errorKey, "error.text.regex_limit");
}

MT_TEST(text_numbers_in_words) {
    constexpr std::pair<std::string_view, std::string_view> examples[] = {
        {"0", "ноль"}, {"1", "один"}, {"2", "два"}, {"5", "пять"}, {"11", "одиннадцать"},
        {"21", "двадцать один"}, {"101", "сто один"}, {"1000", "одна тысяча"},
        {"2000", "две тысячи"}, {"1000000", "один миллион"}, {"-21", "минус двадцать один"}
    };
    for (const auto& [number, words] : examples) expect("number_words", std::string(number), words);
    expect("money_words", "1234.56", "одна тысяча двести тридцать четыре рубля 56 копеек");
    expect("money_words", "1,01", "один рубль 01 копейка");
    expect("money_words", "-0,02", "минус ноль рублей 02 копейки");
    expect("number_words", "21", "twenty-one", mt::Json::Object{{"language", "en"}});
    expect("money_words", "2.10", "two rubles 10 kopecks", mt::Json::Object{{"language", "en"}});
    MT_CHECK(run("number_words", "-9223372036854775808").ok);
    MT_CHECK(run("number_words", "9223372036854775807").ok);
    MT_EQ(run("number_words", "9223372036854775808").errorKey, "error.text.range");
    MT_EQ(run("money_words", "1.234").errorKey, "error.text.number");
}

MT_TEST(text_lorem_and_web_search) {
    const auto lorem = run("lorem", {}, mt::Json::Object{{"paragraphs", 2}});
    MT_CHECK(lorem.ok);
    MT_CHECK(lorem.text.starts_with("Lorem ipsum"));
    MT_CHECK(lorem.text.find("\r\n\r\n") != std::string::npos);
    MT_EQ(run("lorem", {}, mt::Json::Object{{"paragraphs", 0}}).errorKey, "error.text.range");
    expect("search_web", " ёж & 😀 ", "https://duckduckgo.com/?q=%D1%91%D0%B6%20%26%20%F0%9F%98%80");
    expect("search_web", "a+b #?", "https://example.org/find/a%2Bb%20%23%3F?lang=en",
        mt::Json::Object{{"template", "https://example.org/find/{query}?lang=en"}});
    for (const auto pattern : {"file://site/{query}", "https:///{query}", "https://{query}/",
                              "https://example.net/", "https://example.net/{query}/{query}"}) {
        MT_EQ(run("search_web", "x", mt::Json::Object{{"template", pattern}}).errorKey, "error.text.search_template");
    }
    MT_EQ(run("search_web", "").errorKey, "error.text.search_empty");
}

MT_TEST(text_quick_calculator) {
    answer("2 + 3 * 4", "14");
    answer("(2 + 3) * 4", "20");
    answer("2^3^2", "512");
    answer("-2^2", "-4");
    answer("2^-2", "0.25");
    answer("15% от 3400", "510");
    answer("15% of 3400", "510");
    answer("200 + 10%", "220");
    answer("200 - 10%", "180");
    answer("1,25 + 2,5", "3.75");
    answerError("1/(2-2)", "error.text.divide_zero");
    answerError("2+", "error.text.expression");
    MT_CHECK(!mt::quickAnswer("plain words"));
    MT_CHECK(!mt::quickAnswer("конвертировать"));
    MT_CHECK(!mt::quickAnswer("120 usd"));
}

MT_TEST(text_quick_units_in_both_languages) {
    answer("10 км в милях", "6.2137", "text.unit.mi");
    answer("10 kilometers in miles", "6.2137", "text.unit.mi");
    answer("1 in in cm", "2.54", "text.unit.cm");
    answer("1,5 кг в граммах", "1500", "text.unit.g");
    answer("1 kg to grams", "1000", "text.unit.g");
    answer("-40 °C в °F", "-40", "text.unit.f");
    answer("32 F to C", "0", "text.unit.c");
    answer("0 °С в К", "273.15", "text.unit.k");
    answer("0 C into K", "273.15", "text.unit.k");
    answer("1 МБ в кБ", "1000", "text.unit.kb");
    answer("1 MiB to KiB", "1024", "text.unit.kib");
    answer("2 часа в минутах", "120", "text.unit.min");
    answer("60 с в мин", "1", "text.unit.min");
    answer("2 hours to minutes", "120", "text.unit.min");
    answer("36 км/ч в м/с", "10", "text.unit.mps");
    answer("36 km/h to m/s", "10", "text.unit.mps");
    answerError("1 km to kg", "error.text.units");
}


MT_TEST(text_review_extraction_is_linear_on_plain_prose) {
    std::string prose;
    while (prose.size() < 100000) prose += "Съешь ещё этих мягких французских булок да выпей чаю. ";
    for (const auto id : {"extract_phones", "extract_numbers"}) {
        const auto before = std::chrono::steady_clock::now();
        MT_CHECK(run(id, prose).ok);
        MT_CHECK(std::chrono::steady_clock::now() - before < std::chrono::seconds(2));
    }
}

MT_TEST(text_review_regex_test_is_bounded_in_time) {
    const auto before = std::chrono::steady_clock::now();
    run("regex_test", std::string(16000, 'a'), mt::Json::Object{{"pattern", "a*b"}});
    MT_CHECK(std::chrono::steady_clock::now() - before < std::chrono::seconds(2));
}

MT_TEST(text_review_regex_word_boundary_knows_cyrillic) {
    expect("regex_test", "привет мир", "мир", mt::Json::Object{{"pattern", R"(\bмир\b)"}});
}

MT_TEST(text_review_grouped_russian_amounts) {
    expect("money_words", "1 234,56", "одна тысяча двести тридцать четыре рубля 56 копеек");
    expect("money_words", "1\u00a0000 ₽", "одна тысяча рублей 00 копеек");
    expect("number_words", "1 000 000", "один миллион");
    expect("extract_numbers", "Итого 1 234,56", "1 234,56");
    answer("1 000 + 5", "1005");
}

MT_TEST(text_review_layout_keeps_urls_and_correct_words) {
    MT_EQ(mt::fixLayout("Gjcvjnhb https://example.com/path"), "Посмотри https://example.com/path");
    MT_EQ(mt::fixLayout("Привет! rfr ltkf?"), "Привет! как дела?");
}

MT_TEST(text_review_extracts_cyrillic_domain_emails) {
    expect("extract_emails", "anna@пример.рф", "anna@пример.рф");
    expect("extract_emails", "user@xn--e1afmkfd.xn--p1ai", "user@xn--e1afmkfd.xn--p1ai");
}

MT_TEST(text_review_join_lines_keeps_real_hyphens) {
    expect("join_lines", "когда-\nто", "когда-то");
}

MT_TEST(text_review_sentence_case_ignores_inner_dots) {
    expect("sentence", "версия 3.5 раза", "Версия 3.5 раза");
    expect("sentence", "см. www.example.com", "См. www.example.com");
}

MT_TEST(text_review_case_covers_other_letters) {
    expect("upper", "café їжак", "CAFÉ ЇЖАК");
    expect("title", "über café", "Über Café");
    expect("snake", "über alles", "über_alles");
}

MT_TEST(text_review_calculator_hides_binary_noise) {
    answer("100 - 99.9", "0.1");
}

MT_TEST(text_fix_extraction_handles_a_megabyte) {
    constexpr std::string_view samples[] = {
        "Съешь ещё этих мягких французских булок, да выпей чаю. ",
        "В 2024 году было 1 234,56 рублей, 15% от 10 000. Звоните +7 (999) 123-45-67! ",
        "Пишите на anna@example.com, сайт https://example.com/path?a=1 и www.пример.рф/x. ",
        "1 ", "a.", "@", "a@", "123.", "http://", "+7", "www.", "("
    };
    for (const auto sample : samples) {
        std::string input;
        while (input.size() < 1000000) input += sample;
        for (const auto id : {"extract_phones", "extract_numbers", "extract_urls", "extract_emails"}) {
            const auto before = std::chrono::steady_clock::now();
            MT_CHECK(run(id, input).ok);
            MT_CHECK(std::chrono::steady_clock::now() - before < std::chrono::seconds(1));
        }
    }
}

MT_TEST(text_fix_layout_stays_fast_on_repeated_punctuation) {
    for (const std::string_view sample : {"[f ", "'f ", "f? ", "@f ", "rfr' "}) {
        std::string input;
        while (input.size() < 200000) input += sample;
        const auto before = std::chrono::steady_clock::now();
        mt::fixLayout(input + " привет");
        MT_CHECK(std::chrono::steady_clock::now() - before < std::chrono::seconds(2));
    }
}

MT_TEST(text_fix_regex_stops_after_a_second) {
    const std::pair<std::string_view, std::string> heavy[] = {
        {"(a+)+b", std::string(60, 'a')}, {"a{0,5000}b", std::string(65000, 'a')}, {"(.*)(.*)(.*)(.*)x", std::string(5000, 'a')}
    };
    for (const auto& [pattern, input] : heavy) {
        const auto before = std::chrono::steady_clock::now();
        const auto result = run("regex_test", input, mt::Json::Object{{"pattern", pattern}});
        MT_CHECK(std::chrono::steady_clock::now() - before < std::chrono::milliseconds(1500));
        MT_EQ(result.errorKey, "error.text.regex_limit");
    }
}

MT_TEST(text_fix_regex_syntax) {
    const auto matches = [](std::string input, std::string_view pattern, std::string_view expected) {
        expect("regex_test", std::move(input), expected, mt::Json::Object{{"pattern", pattern}});
    };
    matches("мирный мир миру", R"(\bмир\b)", "мир");
    matches("a1 ё3", R"(\w\d)", "a1\r\nё3");
    matches("a-b.c [x]", R"([[\]-])", "-\r\n[\r\n]");
    matches("a&b [z]", "[a&&b]+", "a&b");
    matches("abc 123", "[[:digit:]]+", "123");
    matches("раз\r\nдва", R"(^\S+$)", "раз\r\nдва");
    matches("Привет ПРИВЕТ", "(?i)привет", "Привет\r\nПРИВЕТ");
    matches("a😀b", "a.b", "a😀b");
}

MT_TEST(text_fix_grouped_digits) {
    expect("money_words", "1\u202f234\u202f567,89 руб.",
        "один миллион двести тридцать четыре тысячи пятьсот шестьдесят семь рублей 89 копеек");
    for (const auto suffix : {" ₽", " руб.", " руб", " р", "р", " рублей"}) {
        expect("money_words", "1 000" + std::string(suffix), "одна тысяча рублей 00 копеек");
    }
    expect("money_words", "1 234 руб. 56 коп.", "одна тысяча двести тридцать четыре рубля 56 копеек");
    expect("number_words", "1\u00a0000", "одна тысяча");
    MT_EQ(run("money_words", "100 usd").errorKey, "error.text.number");
    MT_EQ(run("number_words", "1 23").errorKey, "error.text.number");
    answer("15% от 3 400", "510");
    answer("15% от 3\u00a0400", "510");
    answer("1\u202f000 + 5", "1005");
    answer("1 000 км в милях", "621.3712", "text.unit.mi");
    expect("extract_numbers", "1\u00a0234,56 и 1\u202f000, 1,234,567.89", "1\u00a0234,56\r\n1\u202f000\r\n1,234,567.89");
    expect("extract_numbers", "24.12.2026, 10-20, COVID-19, 0.5,0.6", "24\r\n12\r\n2026\r\n10\r\n20\r\n19\r\n0.5\r\n0.6");
}

MT_TEST(text_fix_layout_in_mixed_text) {
    constexpr std::pair<std::string_view, std::string_view> examples[] = {
        {"ghbdtn мир", "привет мир"},
        {"руддщ world", "hello world"},
        {"мир b труд", "мир и труд"},
        {"Скинь pdf файл yf gjxne anna@example.com", "Скинь pdf файл на почту anna@example.com"},
        {"Jnrhjq C:\\Users\\Anna\\file.txt b gjcvjnhb", "Открой C:\\Users\\Anna\\file.txt и посмотри"},
        {"Открой src/text/layout.cpp b gjxbyb", "Открой src/text/layout.cpp и почини"},
        {"Vjq cfqn example.com, gjxnf", "Мой сайт example.com, почта"},
        {"Привет rfcnh.kz", "Привет кастрюля"},
        {"Нужен USB кабель b vsim", "Нужен USB кабель и мышь"},
        {"Договорились, {jhjij", "Договорились, Хорошо"},
        {"Я ;bde d Vjcrdt", "Я живу в Москве"},
        {"Cgfcb,j, всё хорошо", "Спасибо, всё хорошо"},
        {"Он сказал @ghbdtn@ и ушёл", "Он сказал \"привет\" и ушёл"},
        {"Hello, рщц фку нщг?", "Hello, how are you?"},
        {"Привtn, как дела", "Привет, как дела"},
        {"Это C++ rjl", "Это C++ код"},
        {"ПРИВЕТ RFR LTKF", "ПРИВЕТ КАК ДЕЛА"},
        {"Привет, план B", "Ghbdtn? gkfy И"},
        {"dcnhtxf d 15:30", "встреча в 15:30"},
        {"Я уже дома, f ns&", "Я уже дома, а ты?"}
    };
    for (const auto& [input, expected] : examples) MT_EQ(mt::fixLayout(input), expected);
    MT_EQ(mt::fixLayout("example.com"), "учфьздуюсщь");
}

MT_TEST(text_fix_emails) {
    expect("extract_emails", "иван@почта.рф, a@b, test@localhost, 'x.y+z@sub.site.co.uk'", "иван@почта.рф\r\nx.y+z@sub.site.co.uk");
    expect("extract_emails", "anna@example.com.Потом", "anna@example.com");
}

MT_TEST(text_fix_urls) {
    expect("extract_urls", "См. https://example.com/a…, `https://b.org/x` и “https://c.org”, https://d.org\u200b.",
        "https://example.com/a\r\nhttps://b.org/x\r\nhttps://c.org\r\nhttps://d.org");
    expect("extract_urls", "Сайты www.example.com, example.ru/path?x=1, пример.рф и t.me/durov!",
        "www.example.com\r\nexample.ru/path?x=1\r\nпример.рф\r\nt.me/durov");
    expect("extract_urls", "[ссылка](https://ya.ru/maps) (https://en.wikipedia.org/wiki/C_(lang))",
        "https://ya.ru/maps\r\nhttps://en.wikipedia.org/wiki/C_(lang)");
    expect("extract_urls", "anna@example.com, node.js, т.е., 24.12.2026, конец.Начало, ASP.NET, user.name", "");
}

MT_TEST(text_fix_phones) {
    expect("extract_phones", "24.12.2026 12:30, 2026-12-24 10 30 00, 192.168.100.100, ИНН 7707083893, 7707083893, 500100732259", "");
    expect("extract_phones", "1 234 567 890, 4276 1234 5678 9012, паспорт 4510 123456", "");
    expect("extract_phones", "+7 999 123–45–67; +7 999 123\u201145\u201167; +7  999  123  45  67",
        "+7 999 123–45–67\r\n+7 999 123\u201145\u201167\r\n+7  999  123  45  67");
    expect("extract_phones", "+7 999 123-45-67 +7 999 765-43-21 8 900 123 45 67 8 900 765 43 21",
        "+7 999 123-45-67\r\n+7 999 765-43-21\r\n8 900 123 45 67\r\n8 900 765 43 21");
    expect("extract_phones", "(495) 123-45-67, (8 999 123-45-67), 9161234567, 212-555-1234, +375 29 123-45-67",
        "(495) 123-45-67\r\n8 999 123-45-67\r\n9161234567\r\n212-555-1234\r\n+375 29 123-45-67");
}

MT_TEST(text_fix_sentence_case) {
    expect("sentence", "т.е. это работает, и т.д. без сбоев", "Т.е. это работает, и т.д. без сбоев");
    expect("sentence", "привет, США. это 5 руб. за НДС!да", "Привет, США. Это 5 руб. за НДС!да");
    expect("sentence", "ВСЁ КАПСОМ. США ТОЖЕ", "Всё капсом. Сша тоже");
    expect("sentence", "ВНИМАНИЕ! Завтра собрание… идём", "Внимание! Завтра собрание… Идём");
    expect("sentence", "пишите на Anna@Example.com. жду", "Пишите на Anna@Example.com. Жду");
    expect("sentence", "живёт в г. Москва", "Живёт в г. Москва");
}

MT_TEST(text_fix_title_case) {
    expect("title", "1st place", "1st Place");
    expect("title", "2й этаж", "2й Этаж");
    expect("title", "что-то пошло не так", "Что-то Пошло Не Так");
    expect("title", "нью-йорк, ростов-на-дону", "Нью-Йорк, Ростов-на-Дону");
    expect("title", "работа США", "Работа США");
    expect("title", "РАБОТА США", "Работа Сша");
    expect("title", "don't stop www.example.com", "Don't Stop www.example.com");
}

MT_TEST(text_fix_other_letters) {
    expect("lower", "ÀÉÎ ŁÓDŹ ЇЖАК ΑΒΓ", "àéî łódź їжак αβγ");
    expect("invert", "Über Їжак", "üBER їЖАК");
    expect("camel", "über alles für dich", "überAllesFürDich");
    expect("kebab", "Élan Vital", "élan-vital");
    expect("slug", "Über Café, Łódź straße", "uber-cafe-lodz-strasse");
    expect("slug", "Їжак і Єва", "yizhak-i-yeva");
    expect("slug", "Don't и\u0306од", "dont-yod");
}

MT_TEST(text_fix_typography) {
    expect("typography", "Кафе \"Роман \"Война\"\", \"да\"", "Кафе «Роман „Война“», «да»");
    expect("typography", "Монитор 5\" экран \"iPhone 15\"", "Монитор 5\" экран «iPhone 15»");
    expect("typography", "<a href=\"x\" class=\"b\">\"Да\"</a>", "<a href=\"x\" class=\"b\">«Да»</a>");
    expect("typography", "10 - 5, 2020 - 2024, 100 ₽ - 200 ₽, 10 -- 20", "10 - 5, 2020 - 2024, 100 ₽ - 200 ₽, 10 -- 20");
    expect("typography", "цена - 5, слово - дело", "цена\u00a0— 5, слово\u00a0— дело");
}

MT_TEST(text_fix_join_lines) {
    expect("join_lines", "кто-\nнибудь что-\nлибо посмотри-\nка кое-\nкак по-\nрусски по-\nмоему",
        "кто-нибудь что-либо посмотри-ка кое-как по-русски по-моему");
    expect("join_lines", "бумаж-\nка мес-\nто по-\nказать", "бумажка место показать");
    expect("join_lines", "Нью-\nЙорк COVID-\n19 слово -\nдело", "Нью-Йорк COVID-19 слово - дело");
}

MT_TEST(text_fix_calculator) {
    answer("1/3", "0.333333333333");
    answer("0.1+0.2-0.3", "0");
    answer("2^40", "1099511627776");
    answer("2+2=", "4");
    answer("10:4", "2.5");
    answer("2(3+4)", "14");
    answer("5 х 5", "25");
    for (const auto text : {"24.12.2026", "24/12/2026", "2026-12-24", "12:30", "+7 999 123-45-67", "8-800-555-35-35",
                            "123-45-67", "192.168.1.1"}) {
        MT_CHECK(!mt::quickAnswer(text));
    }
}

MT_TEST(text_fix_units) {
    answer("1 милю в км", "1.6093", "text.unit.km");
    answer("1 тонну в кг", "1000", "text.unit.kg");
    answer("2 дюйма в см", "5.08", "text.unit.cm");
    answer("10 км в мили", "6.2137", "text.unit.mi");
    answer("3 недели в днях", "21", "text.unit.d");
    answer("2 года в днях", "730", "text.unit.d");
    answer("1 байт в битах", "8", "text.unit.bit");
    answer("10 узлов в км/ч", "18.52", "text.unit.kph");
    answer("100 км/ч в узлах", "53.9957", "text.unit.knot");
    answer("100 миль в час в км/ч", "160.9344", "text.unit.kph");
    answer("36,6 градусов цельсия в фаренгейты", "97.88", "text.unit.f");
    answer("20 С в F", "68", "text.unit.f");
    answer("10 км в милях =", "6.2137", "text.unit.mi");
    answer("0.15 mm to m", "0.00015", "text.unit.m");
    answer("-273,15 °C в K", "0", "text.unit.k");
    answerError("-300 c в f", "error.text.range");
    answerError("-1 k to c", "error.text.range");
}
