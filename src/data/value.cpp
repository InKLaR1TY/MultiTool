#include "detail.h"

namespace mt::data::detail {

namespace {

unsigned hex(char c) {
    if (digit(c)) return static_cast<unsigned>(c - '0');
    if (c >= 'a' && c <= 'f') return static_cast<unsigned>(c - 'a' + 10);
    if (c >= 'A' && c <= 'F') return static_cast<unsigned>(c - 'A' + 10);
    return 16;
}

unsigned escapeCode(Cursor& cursor, std::size_t digits) {
    unsigned code = 0;
    for (std::size_t i = 0; i < digits; ++i) {
        const auto part = hex(cursor.take());
        if (part == 16) fail();
        code = code * 16 + part;
    }
    return code;
}

void escape(Cursor& cursor, std::string& out, Format format) {
    switch (cursor.take()) {
    case '"': out.push_back('"'); break;
    case '\\': out.push_back('\\'); break;
    case 'b': out.push_back('\b'); break;
    case 'f': out.push_back('\f'); break;
    case 'n': out.push_back('\n'); break;
    case 'r': out.push_back('\r'); break;
    case 't': out.push_back('\t'); break;
    case '/':
        if (format == Format::Toml) fail();
        out.push_back('/');
        break;
    case 'u': {
        auto code = escapeCode(cursor, 4);
        if (format == Format::Json && code >= 0xd800 && code <= 0xdbff) {
            cursor.expect("\\u");
            const auto low = escapeCode(cursor, 4);
            if (low < 0xdc00 || low > 0xdfff) fail();
            code = 0x10000 + ((code - 0xd800) << 10) + low - 0xdc00;
        }
        utf8(out, code);
        break;
    }
    case 'U':
        if (format == Format::Json) fail();
        utf8(out, escapeCode(cursor, 8));
        break;
    case 'x':
        if (format != Format::Yaml) fail();
        utf8(out, escapeCode(cursor, 2));
        break;
    case '0':
        if (format != Format::Yaml) fail();
        out.push_back('\0');
        break;
    case 'a':
        if (format != Format::Yaml) fail();
        out.push_back('\a');
        break;
    case 'v':
        if (format != Format::Yaml) fail();
        out.push_back('\v');
        break;
    case 'e':
        if (format != Format::Yaml) fail();
        out.push_back('\x1b');
        break;
    case ' ':
        if (format != Format::Yaml) fail();
        out.push_back(' ');
        break;
    case 'N':
        if (format != Format::Yaml) fail();
        utf8(out, 0x85);
        break;
    case '_':
        if (format != Format::Yaml) fail();
        utf8(out, 0xa0);
        break;
    case 'L':
        if (format != Format::Yaml) fail();
        utf8(out, 0x2028);
        break;
    case 'P':
        if (format != Format::Yaml) fail();
        utf8(out, 0x2029);
        break;
    default: fail();
    }
}

std::size_t digitsAt(std::string_view& text, unsigned radix, bool separators) {
    std::size_t count = 0;
    while (!text.empty() && hex(text.front()) < radix) {
        text.remove_prefix(1);
        ++count;
        if (separators && text.starts_with('_') && text.size() > 1 && hex(text[1]) < radix) {
            text.remove_prefix(1);
        }
    }
    return count;
}

bool numberCore(std::string_view text, bool loose, bool separators) {
    if (text.starts_with('-') || (loose && text.starts_with('+'))) text.remove_prefix(1);
    const bool zero = text.starts_with('0');
    const auto whole = digitsAt(text, 10, separators);
    if (!loose && (whole == 0 || (zero && whole != 1))) return false;
    std::size_t fraction = 0;
    if (text.starts_with('.')) {
        text.remove_prefix(1);
        fraction = digitsAt(text, 10, separators);
        if (!loose && fraction == 0) return false;
    }
    if (whole == 0 && fraction == 0) return false;
    if (text.starts_with('e') || text.starts_with('E')) {
        text.remove_prefix(1);
        if (text.starts_with('+') || text.starts_with('-')) text.remove_prefix(1);
        if (digitsAt(text, 10, separators) == 0) return false;
    }
    return text.empty();
}

bool based(std::string_view text, bool separators) {
    if (text.size() < 3 || text[0] != '0') return false;
    unsigned radix = 0;
    switch (text[1]) {
    case 'b': radix = 2; break;
    case 'o': radix = 8; break;
    case 'x': radix = 16; break;
    default: return false;
    }
    text.remove_prefix(2);
    return digitsAt(text, radix, separators) != 0 && text.empty();
}

std::string normalizedDecimal(std::string_view text) {
    std::string result(text);
    std::erase(result, '_');
    if (result.starts_with('+')) result.erase(0, 1);
    const std::size_t sign = result.starts_with('-') ? 1 : 0;
    auto start = sign;
    while (start + 1 < result.size() && result[start] == '0' && digit(result[start + 1])) ++start;
    result.erase(sign, start - sign);
    if (result[sign] == '.') result.insert(sign, 1, '0');
    const auto dot = result.find('.');
    if (dot != result.npos && (dot + 1 == result.size() || !digit(result[dot + 1]))) {
        result.insert(dot + 1, 1, '0');
    }
    return result;
}

int two(std::string_view value) {
    if (value.size() < 2 || !digit(value[0]) || !digit(value[1])) return -1;
    return (value[0] - '0') * 10 + value[1] - '0';
}

bool clock(std::string_view& text) {
    if (text.size() < 8 || text[2] != ':' || text[5] != ':') return false;
    const int hour = two(text);
    const int minute = two(text.substr(3));
    const int second = two(text.substr(6));
    if (hour < 0 || hour > 23 || minute < 0 || minute > 59 || second < 0 || second > 60) return false;
    text.remove_prefix(8);
    if (text.starts_with('.')) {
        text.remove_prefix(1);
        if (!digitsAt(text, 10, false)) return false;
    }
    return true;
}

bool calendar(std::string_view text) {
    if (text.size() < 10 || text[4] != '-' || text[7] != '-') return false;
    const int century = two(text);
    const int yearPart = two(text.substr(2));
    const int month = two(text.substr(5));
    const int day = two(text.substr(8));
    if (century < 0 || yearPart < 0 || month < 1 || month > 12 || day < 1) return false;
    const int year = century * 100 + yearPart;
    constexpr int days[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    const bool leap = month == 2 && year % 4 == 0 && (year % 100 != 0 || year % 400 == 0);
    return day <= days[month - 1] + (leap ? 1 : 0);
}

Value readJson(Cursor& cursor, std::size_t depth);

Value jsonObject(Cursor& cursor, std::size_t depth) {
    Members members;
    cursor.ws();
    if (cursor.eat("}")) return {std::move(members.values)};
    do {
        cursor.ws();
        auto key = quoted(cursor, '"', Format::Json);
        cursor.ws();
        cursor.expect(":");
        members.add(std::move(key), readJson(cursor, depth + 1));
        cursor.ws();
    } while (cursor.eat(","));
    cursor.expect("}");
    return {std::move(members.values)};
}

Value jsonArray(Cursor& cursor, std::size_t depth) {
    Value::Array values;
    cursor.ws();
    if (cursor.eat("]")) return {std::move(values)};
    do {
        values.push_back(readJson(cursor, depth + 1));
        cursor.ws();
    } while (cursor.eat(","));
    cursor.expect("]");
    return {std::move(values)};
}

Value readJson(Cursor& cursor, std::size_t depth) {
    depthLimit(depth);
    cursor.work.count();
    cursor.ws();
    if (cursor.eat("{")) return jsonObject(cursor, depth);
    if (cursor.eat("[")) return jsonArray(cursor, depth);
    if (cursor.eat("null")) return {};
    if (cursor.eat("true")) return {true};
    if (cursor.eat("false")) return {false};
    if (cursor.peek() == '"') return {quoted(cursor, '"', Format::Json)};
    const auto original = cursor.rest;
    while (digit(cursor.peek()) || (cursor.peek() != '\0' && "+-.eE"sv.find(cursor.peek()) != std::string_view::npos)) {
        cursor.take();
    }
    const auto token = original.substr(0, original.size() - cursor.rest.size());
    if (!decimal(token)) fail();
    return {Number{std::string(token)}};
}

void flowWrite(const Value& value, Format format, Sink& out, Work& work);

void flowObject(const Value::Object& object, Format format, Sink& out, Work& work) {
    out.put('{');
    bool first = true;
    for (const auto& [key, item] : object) {
        if (!std::exchange(first, false)) out.add(", ");
        quote(out, key, format, work);
        out.add(": ");
        flowWrite(item, format, out, work);
    }
    out.put('}');
}

void flowArray(const Value::Array& array, Format format, Sink& out, Work& work) {
    out.put('[');
    bool first = true;
    for (const auto& item : array) {
        if (!std::exchange(first, false)) out.add(", ");
        flowWrite(item, format, out, work);
    }
    out.put(']');
}

void flowWrite(const Value& value, Format format, Sink& out, Work& work) {
    work.check();
    std::visit([&](const auto& item) {
        using T = std::decay_t<decltype(item)>;
        if constexpr (std::is_same_v<T, Value::Object>) flowObject(item, format, out, work);
        else if constexpr (std::is_same_v<T, Value::Array>) flowArray(item, format, out, work);
        else if constexpr (std::is_same_v<T, bool>) out.add(item ? "true" : "false");
        else if constexpr (std::is_same_v<T, std::nullptr_t>) out.add("null");
        else if constexpr (std::is_same_v<T, std::string>) quote(out, item, format, work);
        else if constexpr (std::is_same_v<T, DateTime>) {
            quote(out, item.text, format, work);
            work.notice("notice.data.type_loss");
        } else {
            const auto text = numberText(item, format, work);
            if (text.empty()) quote(out, item.text, format, work);
            else out.add(text);
        }
    }, value.data);
}

}

void appendEscape(Cursor& cursor, std::string& out, Format format) { escape(cursor, out, format); }

void validateText(std::string_view text, Work& work) {
    Cursor cursor{text, work};
    while (!cursor.rest.empty()) {
        const auto lead = static_cast<unsigned char>(cursor.take());
        if (lead < 0x80) continue;
        unsigned code = 0;
        unsigned minimum = 0;
        int count = 0;
        if (lead >= 0xc2 && lead <= 0xdf) {
            code = lead & 0x1f;
            minimum = 0x80;
            count = 1;
        } else if (lead >= 0xe0 && lead <= 0xef) {
            code = lead & 0x0f;
            minimum = 0x800;
            count = 2;
        } else if (lead >= 0xf0 && lead <= 0xf4) {
            code = lead & 0x07;
            minimum = 0x10000;
            count = 3;
        } else {
            fail("error.data.encoding");
        }
        if (cursor.rest.size() < static_cast<std::size_t>(count)) fail("error.data.encoding");
        for (int i = 0; i < count; ++i) {
            const auto byte = static_cast<unsigned char>(cursor.take());
            if ((byte & 0xc0) != 0x80) fail("error.data.encoding");
            code = (code << 6) | (byte & 0x3f);
        }
        if (code < minimum || code > 0x10ffff || (code >= 0xd800 && code <= 0xdfff)) fail("error.data.encoding");
    }
}

std::string_view inputText(std::string_view text, Work& work) {
    if (text.size() > maxBytes) fail("error.data.limit");
    if (text.starts_with("\xef\xbb\xbf")) text.remove_prefix(3);
    validateText(text, work);
    return text;
}

void utf8(std::string& out, unsigned code) {
    if (code > 0x10ffff || (code >= 0xd800 && code <= 0xdfff)) fail();
    if (code < 0x80) {
        out.push_back(static_cast<char>(code));
    } else {
        if (code < 0x800) out.push_back(static_cast<char>(0xc0 | (code >> 6)));
        else if (code < 0x10000) out.push_back(static_cast<char>(0xe0 | (code >> 12)));
        else {
            out.push_back(static_cast<char>(0xf0 | (code >> 18)));
            out.push_back(static_cast<char>(0x80 | ((code >> 12) & 0x3f)));
        }
        if (code >= 0x800) out.push_back(static_cast<char>(0x80 | ((code >> 6) & 0x3f)));
        out.push_back(static_cast<char>(0x80 | (code & 0x3f)));
    }
}

std::string quoted(Cursor& cursor, char delimiter, Format format) {
    cursor.expect(std::string_view(&delimiter, 1));
    std::string out;
    while (!cursor.rest.empty()) {
        const auto c = cursor.take();
        if (c == delimiter) {
            if (format != Format::Yaml || delimiter != '\'' || !cursor.eat("'")) return out;
        } else if (c == '\\' && delimiter == '"') {
            escape(cursor, out, format);
            continue;
        }
        if (static_cast<unsigned char>(c) < 0x20 && !(format != Format::Json && c == '\t')) fail();
        if (format == Format::Toml && c == '\x7f') fail();
        out.push_back(c);
    }
    fail();
}

void quote(Sink& out, std::string_view text, Format format, Work& work) {
    constexpr char digits[] = "0123456789abcdef";
    out.put('"');
    Cursor cursor{text, work};
    while (!cursor.rest.empty()) {
        const auto c = static_cast<unsigned char>(cursor.take());
        switch (c) {
        case '\\': out.add("\\\\"); break;
        case '"': out.add("\\\""); break;
        case '\n': out.add("\\n"); break;
        case '\r': out.add("\\r"); break;
        case '\t': out.add("\\t"); break;
        default:
            if (c < 0x20 || (format == Format::Toml && c == 0x7f)) {
                const char escaped[] = {'\\', 'u', '0', '0', digits[c >> 4], digits[c & 15]};
                out.add(std::string_view(escaped, 6));
            } else {
                out.put(static_cast<char>(c));
            }
        }
    }
    out.put('"');
}

bool decimal(std::string_view text, bool loose) { return numberCore(text, loose, false); }

bool tomlNumber(std::string_view text) {
    if (text == "inf" || text == "-inf" || text == "+inf" ||
        text == "nan" || text == "-nan" || text == "+nan") return true;
    if (text.starts_with('+')) {
        text.remove_prefix(1);
        return !text.starts_with('-') && numberCore(text, false, true);
    }
    return based(text, true) || numberCore(text, false, true);
}

bool yamlNumber(std::string_view text) {
    const auto unsignedText = (text.starts_with('+') || text.starts_with('-')) ? text.substr(1) : text;
    return unsignedText == ".inf" || unsignedText == ".Inf" || unsignedText == ".INF" ||
           text == ".nan" || text == ".NaN" || text == ".NAN" || based(text, false) ||
           decimal(text, true);
}

bool dateTime(std::string_view text) {
    if (!calendar(text)) return clock(text) && text.empty();
    text.remove_prefix(10);
    if (text.empty()) return true;
    if (!text.starts_with('T') && !text.starts_with('t') && !text.starts_with(' ')) return false;
    text.remove_prefix(1);
    if (!clock(text)) return false;
    if (text.empty() || text == "Z" || text == "z") return true;
    if (text.size() != 6 || (text[0] != '+' && text[0] != '-') || text[3] != ':') return false;
    const auto hour = two(text.substr(1));
    const auto minute = two(text.substr(4));
    return hour >= 0 && hour < 24 && minute >= 0 && minute < 60;
}

std::string numberText(const Number& value, Format format, Work& work) {
    const auto text = std::string_view(value.text);
    if (format == Format::Yaml && yamlNumber(text)) return value.text;
    if (format == Format::Toml && tomlNumber(text)) return value.text;
    if (decimal(text)) return value.text;
    if (format == Format::Yaml && based(text, true)) {
        auto written = value.text;
        std::erase(written, '_');
        work.notice("notice.data.number_spelling");
        return written;
    }
    if (format == Format::Yaml && value.syntax == Number::Syntax::Toml && text.ends_with("inf")) {
        work.notice("notice.data.number_spelling");
        return text.starts_with('-') ? "-.inf" : ".inf";
    }
    if (format == Format::Yaml && value.syntax == Number::Syntax::Toml && text.ends_with("nan")) {
        work.notice("notice.data.number_spelling");
        return ".nan";
    }
    if (format == Format::Toml && value.syntax == Number::Syntax::Yaml) {
        const auto token = text.starts_with('+') || text.starts_with('-') ? text.substr(1) : text;
        if (token == ".inf" || token == ".Inf" || token == ".INF") {
            work.notice("notice.data.number_spelling");
            return text.starts_with('-') ? "-inf" : "inf";
        }
        if (token == ".nan" || token == ".NaN" || token == ".NAN") {
            work.notice("notice.data.number_spelling");
            return "nan";
        }
    }
    const bool tomlDecimal = value.syntax == Number::Syntax::Toml && !based(text, true) &&
                             text.find_first_not_of("0123456789_+-.eE") == text.npos;
    if (decimal(text, true) || tomlDecimal) {
        work.notice("notice.data.number_spelling");
        return normalizedDecimal(text);
    }
    work.notice("notice.data.type_loss");
    return {};
}

void validateValue(const Value& value, Work& work, std::size_t depth) {
    depthLimit(depth);
    work.count();
    std::visit([&](const auto& item) {
        using T = std::decay_t<decltype(item)>;
        if constexpr (std::is_same_v<T, Value::Object>) {
            std::set<std::string_view> keys;
            for (const auto& [key, child] : item) {
                work.charge(key.size());
                validateText(key, work);
                if (!keys.insert(key).second) fail("error.data.duplicate_key");
                validateValue(child, work, depth + 1);
            }
        } else if constexpr (std::is_same_v<T, Value::Array>) {
            for (const auto& child : item) validateValue(child, work, depth + 1);
        } else if constexpr (std::is_same_v<T, std::string>) {
            work.charge(item.size());
            validateText(item, work);
        } else if constexpr (std::is_same_v<T, Number>) {
            work.charge(item.text.size());
            const auto text = std::string_view(item.text);
            if (!(item.syntax == Number::Syntax::Decimal && decimal(text)) &&
                !(item.syntax == Number::Syntax::Toml && tomlNumber(text)) &&
                !(item.syntax == Number::Syntax::Yaml && yamlNumber(text))) fail();
        } else if constexpr (std::is_same_v<T, DateTime>) {
            work.charge(item.text.size());
            if (!dateTime(item.text)) fail();
        }
    }, value.data);
}

}

namespace mt::data {

Result<Value> readValue(Format format, std::string_view input, std::stop_token stop) noexcept {
    return detail::guard<Value>(stop, [&](detail::Work& work) -> Value {
        input = detail::inputText(input, work);
        switch (format) {
        case Format::Json: {
            detail::Cursor cursor{input, work};
            auto value = detail::readJson(cursor, 1);
            cursor.ws();
            if (!cursor.rest.empty()) detail::fail();
            return value;
        }
        case Format::Yaml: return detail::readYaml(input, work);
        case Format::Toml: return detail::readToml(input, work);
        case Format::Ini: return detail::readIni(input, work);
        case Format::Xml: return detail::readXml(input, work);
        }
        detail::fail("error.data.format");
    });
}

Result<std::string> writeValue(Format format, const Value& value, std::stop_token stop) noexcept {
    return detail::guard<std::string>(stop, [&](detail::Work& work) {
        detail::validateValue(value, work);
        detail::Sink out;
        switch (format) {
        case Format::Json:
        case Format::Yaml:
            detail::flowWrite(value, format, out, work);
            out.put('\n');
            break;
        case Format::Toml: detail::writeToml(value, out, work); break;
        case Format::Ini: detail::writeIni(value, out, work); break;
        case Format::Xml: detail::writeXml(value, out, work); break;
        default: detail::fail("error.data.format");
        }
        return std::move(out.text);
    });
}

Result<std::string> convertValue(Format source, Format target, std::string_view input, std::stop_token stop) noexcept {
    auto parsed = readValue(source, input, stop);
    if (!parsed) return {{}, parsed.errorKey, {}};
    auto written = writeValue(target, parsed.value, stop);
    if (!written || parsed.notices.empty()) return written;
    return detail::guard<std::string>(stop, [&](detail::Work& work) {
        for (auto& notice : parsed.notices) work.notice(notice.key);
        for (auto& notice : written.notices) work.notice(notice.key);
        return std::move(written.value);
    });
}

}
