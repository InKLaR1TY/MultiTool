#include "scan.h"
#include "transforms.h"
#include "shared/strings.h"

#include <algorithm>

namespace mt {
namespace {

using namespace text_detail;

enum class Extract { Urls, Emails, Phones, Numbers };

ActionResult wideResult(std::wstring_view value) {
    const auto encoded = wideToUtf8(value);
    return encoded ? success(*encoded) : failure("error.text.encoding");
}

template<class Transform>
auto transform(Transform function) {
    return [function](std::wstring_view value, const Json&) {
        return wideResult(function(value));
    };
}

ActionResult extract(std::wstring_view input, Extract kind) {
    std::wstring result;
    const auto collect = [&](const auto& spans) {
        for (const auto& span : spans) {
            if (!result.empty()) result += L"\r\n";
            result += input.substr(span.start, span.end - span.start);
        }
    };
    switch (kind) {
    case Extract::Urls: collect(findUrls(input)); break;
    case Extract::Emails: collect(findEmails(input)); break;
    case Extract::Phones: collect(findPhones(input)); break;
    case Extract::Numbers: collect(findNumbers(input)); break;
    }
    return wideResult(result);
}

ActionResult regexTest(std::wstring_view input, const Json& params) {
    if (!params["pattern"].isString()) return failure("error.action.params");
    const auto pattern = utf8ToWide(params["pattern"].asString());
    if (!pattern) return failure("error.text.encoding");
    if (pattern->size() > 512 || input.size() > 65536) return failure("error.text.regex_limit");
    return findMatches(input, *pattern);
}

constexpr std::string_view searchDefault = "https://duckduckgo.com/?q={query}";

std::string encodeQuery(std::string_view query) {
    constexpr std::string_view hex = "0123456789ABCDEF";
    std::string result;
    for (const auto ch : query) {
        if ((ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
            ch == '-' || ch == '.' || ch == '_' || ch == '~') {
            result += ch;
        } else {
            const auto byte = static_cast<unsigned char>(ch);
            result += '%';
            result += hex[byte >> 4];
            result += hex[byte & 15];
        }
    }
    return result;
}

ActionResult searchWeb(std::wstring_view input, const Json& params) {
    if (!params["template"].isString()) return failure("error.action.params");
    const auto& pattern = params["template"].asString();
    if ((!pattern.starts_with("https://") && !pattern.starts_with("http://")) ||
        std::ranges::any_of(pattern, [](unsigned char ch) { return ch <= ' ' || ch == 0x7f || ch == '\\'; })) {
        return failure("error.text.search_template");
    }
    const auto authorityStart = pattern.find("://") + 3;
    const auto authorityEnd = pattern.find_first_of("/?#", authorityStart);
    const auto placeholder = pattern.find("{query}");
    if (authorityEnd == pattern.npos || authorityEnd == authorityStart || placeholder == pattern.npos ||
        placeholder < authorityEnd || pattern.find("{query}", placeholder + 7) != pattern.npos ||
        std::string_view(pattern).substr(authorityStart, authorityEnd - authorityStart).find('@') != pattern.npos) {
        return failure("error.text.search_template");
    }
    input = trim(input);
    if (input.empty()) return failure("error.text.search_empty");
    const auto query = wideToUtf8(input);
    if (!query) return failure("error.text.encoding");
    auto result = pattern;
    result.replace(placeholder, 7, encodeQuery(*query));
    return success(std::move(result));
}

ActionResult lorem(std::wstring_view, const Json& params) {
    if (!params["paragraphs"].isInt()) return failure("error.action.params");
    const auto paragraphs = params["paragraphs"].asInt();
    if (paragraphs < 1 || paragraphs > 50) return failure("error.text.range");
    constexpr std::string_view samples[] = {
        "Lorem ipsum dolor sit amet, consectetur adipiscing elit. Sed do eiusmod tempor incididunt ut labore et dolore magna aliqua.",
        "Ut enim ad minim veniam, quis nostrud exercitation ullamco laboris nisi ut aliquip ex ea commodo consequat.",
        "Duis aute irure dolor in reprehenderit in voluptate velit esse cillum dolore eu fugiat nulla pariatur."
    };
    std::string result;
    for (std::int64_t index = 0; index < paragraphs; ++index) {
        if (index) result += "\r\n\r\n";
        result += samples[static_cast<std::size_t>(index) % std::size(samples)];
    }
    return success(std::move(result));
}

ActionResult spellNumber(std::wstring_view input, const Json& params, bool money) {
    const auto& language = params["language"].asString();
    if (language != "ru" && language != "en") return failure("error.action.params");
    return numberWords(input, money, language == "en");
}

}

void registerTextActions(ActionRegistry& registry) {
    const auto add = [&](std::string_view name, std::string_view result, std::vector<std::string> keywords,
                         auto handler, std::vector<ActionParam> params = {}, ContextKind context = ContextKind::Text) {
        auto id = "text." + std::string(name);
        registry.add({id, std::move(keywords), context, {}, 0, std::move(params), "palette", std::string(result), id},
            [handler](const ActionContext& current, const Json& supplied) {
                const auto input = utf8ToWide(current.text);
                if (!input) return failure("error.text.encoding");
                return handler(*input, supplied);
            });
    };

    registry.add({"text.layout", {"layout", "keyboard", "раскладка", "клавиатура"}, ContextKind::Text,
        {}, 0, {}, "palette", "replace", "text.layout"},
        [](const ActionContext& context, const Json&) {
            if (!utf8ToWide(context.text)) return failure("error.text.encoding");
            return success(fixLayout(context.text));
        });
    const auto addCase = [&](std::string_view name, LetterCase mode, std::vector<std::string> keywords) {
        add(name, "replace", std::move(keywords), transform([mode](auto value) { return changeCase(value, mode); }));
    };
    addCase("upper", LetterCase::Upper, {"uppercase", "caps", "верхний", "прописные"});
    addCase("lower", LetterCase::Lower, {"lowercase", "нижний", "строчные"});
    addCase("title", LetterCase::Title, {"title", "заголовок"});
    addCase("sentence", LetterCase::Sentence, {"sentence", "предложение"});
    addCase("invert", LetterCase::Invert, {"invert", "инверсия"});

    const auto addIdentifier = [&](std::string_view name, wchar_t separator, std::vector<std::string> keywords) {
        add(name, "replace", std::move(keywords), transform([separator](auto value) { return identifier(value, separator); }));
    };
    addIdentifier("camel", 0, {"camelcase", "верблюжий"});
    addIdentifier("snake", L'_', {"snake_case", "подчёркивание"});
    addIdentifier("kebab", L'-', {"kebab-case", "дефис"});

    add("translit", "replace", {"transliteration", "транслит", "гост"}, [](auto input, const Json& params) {
        const auto& mode = params["mode"].asString();
        if (mode != "gost" && mode != "links") return failure("error.action.params");
        return wideResult(transliterate(input, mode == "links"));
    }, {{"mode", "select", "gost", Json::Array{"gost", "links"}}});
    add("slug", "replace", {"slug", "url", "адрес", "ссылка"}, transform(slug));
    add("trim", "replace", {"trim", "spaces", "пробелы", "чистка"}, transform(cleanSpaces));
    add("join_lines", "replace", {"join", "pdf", "склеить", "переносы"}, transform(joinLines));
    add("typography", "replace", {"typography", "quotes", "типографика", "кавычки", "тире"}, transform(typography));
    add("plain_paste", "replace", {"plain", "paste", "вставить", "форматирование"},
        [](auto input, const Json&) { return wideResult(input); });

    const auto addLines = [&](std::string_view name, LineOperation operation, std::vector<std::string> keywords) {
        add(name, "replace", std::move(keywords), transform([operation](auto value) { return transformLines(value, operation); }));
    };
    addLines("sort", LineOperation::Sort, {"sort", "alphabetical", "сортировка"});
    addLines("unique", LineOperation::Unique, {"unique", "duplicates", "дубли"});
    addLines("reverse", LineOperation::Reverse, {"reverse", "обратный"});
    addLines("number", LineOperation::Number, {"number", "enumerate", "нумерация"});

    const auto addExtract = [&](std::string_view name, Extract kind, std::vector<std::string> keywords) {
        add(name, "show", std::move(keywords), [kind](auto value, const Json&) { return extract(value, kind); });
    };
    addExtract("extract_urls", Extract::Urls, {"url", "links", "ссылки"});
    addExtract("extract_emails", Extract::Emails, {"email", "mail", "почта"});
    addExtract("extract_phones", Extract::Phones, {"phone", "телефон"});
    addExtract("extract_numbers", Extract::Numbers, {"numbers", "числа"});

    add("count", "show", {"count", "word count", "подсчёт", "символы"}, [](auto input, const Json&) {
        return countText(input);
    });
    add("diff", "show", {"diff", "compare", "сравнение"}, [](auto input, const Json& params) {
        if (!params["other"].isString()) return failure("error.action.params");
        const auto other = utf8ToWide(params["other"].asString());
        return other ? diffText(input, *other) : failure("error.text.encoding");
    }, {{"other", "string", nullptr, {}}});
    add("regex_test", "show", {"regex", "regexp", "регулярные выражения"}, regexTest,
        {{"pattern", "string", nullptr, {}}});
    const std::vector<ActionParam> language = {{"language", "select", "ru", Json::Array{"ru", "en"}}};
    add("number_words", "show", {"number to words", "число", "прописью"},
        [](auto input, const Json& params) { return spellNumber(input, params, false); }, language);
    add("money_words", "show", {"amount", "money", "сумма", "рубли", "прописью"},
        [](auto input, const Json& params) { return spellNumber(input, params, true); }, language);
    add("lorem", "show", {"lorem", "placeholder", "рыба", "заполнитель"}, lorem,
        {{"paragraphs", "int", 1, {}}}, ContextKind::None);
    add("search_web", "none", {"search", "web", "поиск", "интернет"}, searchWeb,
        {{"template", "string", searchDefault, {}}});
}

}

