#include "detail.h"

#include <windows.h>

#include <array>
#include <chrono>
#include <cmath>
#include <format>

namespace mt::sheets::detail {

std::optional<double> number(std::string_view text) {
    if (text.starts_with('+')) text.remove_prefix(1);
    if (text.empty()) return {};
    double result = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), result);
    if (error != std::errc{} || end != text.data() + text.size() || !std::isfinite(result)) return {};
    return result;
}

bool safeNumber(std::string_view text) {
    if (text.empty() || text.size() > 17 || text == "-0") return false;
    if (text.starts_with('-')) text.remove_prefix(1);
    const auto dot = text.find('.');
    const auto whole = text.substr(0, dot);
    if (whole.empty() || (whole.size() > 1 && whole.front() == '0')) return false;
    const auto digits = [](char c) { return c >= '0' && c <= '9'; };
    if (!std::all_of(whole.begin(), whole.end(), digits)) return false;
    if (dot == text.npos) return whole.size() <= 15;
    const auto fraction = text.substr(dot + 1);
    if (fraction.empty() || (fraction.back() == '0' && fraction.size() != 2) || whole.size() + fraction.size() > 15) return false;
    return std::all_of(fraction.begin(), fraction.end(), digits);
}

const std::string& shortDate() {
    static const std::string format = [] {
        wchar_t text[80]{};
        const auto size = GetLocaleInfoEx(LOCALE_NAME_USER_DEFAULT, LOCALE_SSHORTDATE, text, 80);
        std::string result;
        for (int at = 0; at + 1 < size; ++at) {
            if (text[at] > 0x7E) return std::string("yyyy-mm-dd");
            if (text[at] != L'\'') result += static_cast<char>(text[at] == L'M' ? L'm' : text[at]);
        }
        return result.empty() ? std::string("yyyy-mm-dd") : result;
    }();
    return format;
}

const std::string& shortDateTime() {
    static const std::string format = shortDate() + " h:mm";
    return format;
}

std::string_view standardFormat(unsigned id) {
    switch (id) {
    case 0: return "General";
    case 1: return "0";
    case 2: return "0.00";
    case 3: return "#,##0";
    case 4: return "#,##0.00";
    case 5: case 6: return "$#,##0;($#,##0)";
    case 7: case 8: return "$#,##0.00;($#,##0.00)";
    case 9: return "0%";
    case 10: return "0.00%";
    case 11: return "0.00E+00";
    case 12: return "# ?/?";
    case 13: return "# ??" "/??";
    case 14: return shortDate();
    case 15: return "d-mmm-yy";
    case 16: return "d-mmm";
    case 17: return "mmm-yy";
    case 18: return "h:mm AM/PM";
    case 19: return "h:mm:ss AM/PM";
    case 20: return "h:mm";
    case 21: return "h:mm:ss";
    case 22: return shortDateTime();
    case 27: case 30: case 36: case 50: case 57: return "yyyy/m/d";
    case 28: case 31: case 54: case 58: return "yyyy\"年\"m\"月\"d\"日\"";
    case 29: case 32: case 53: case 56: return "yyyy\"年\"m\"月\"";
    case 33: case 55: return "m\"月\"d\"日\"";
    case 34: case 51: return "yyyy/m";
    case 35: case 52: return "m/d";
    case 37: case 38: return "#,##0;(#,##0)";
    case 39: case 40: return "#,##0.00;(#,##0.00)";
    case 41: return "#,##0;(#,##0);\"-\"";
    case 42: return "$#,##0;($#,##0);$\"-\"";
    case 43: return "#,##0.00;(#,##0);\"-\"";
    case 44: return "$#,##0.00;($#,##0.00);$\"-\"";
    case 45: return "mm:ss";
    case 46: return "[h]:mm:ss";
    case 47: return "mm:ss.0";
    case 48: return "##0.0E+0";
    case 49: return "@";
    default: return {};
    }
}

namespace {

char lower(char c) {
    return c >= 'A' && c <= 'Z' ? static_cast<char>(c + ('a' - 'A')) : c;
}

bool iequal(std::string_view a, std::string_view b) {
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(),
        [](char x, char y) { return lower(x) == lower(y); });
}

enum class Kind { General, Literal, Pattern, Date, Elapsed, Period, Condition };

struct Token {
    Kind kind;
    std::string_view text;
};

using Pattern = std::vector<Token>;

void tokenize(std::string_view format, std::vector<Pattern>& sections) {
    sections.emplace_back();
    for (std::size_t i = 0; i < format.size();) {
        const auto c = format[i];
        auto end = i + 1;
        auto start = i;
        auto kind = Kind::Pattern;
        if (c == ';') {
            sections.emplace_back();
            ++i;
            continue;
        }
        if (c == '"') {
            const auto closing = format.find('"', end);
            if (closing == format.npos) break;
            sections.back().push_back({Kind::Literal, format.substr(end, closing - end)});
            i = closing + 1;
            continue;
        }
        if (c == '\\' || c == '_' || c == '*') {
            if (end < format.size()) {
                auto next = end + 1;
                while (next < format.size() && (static_cast<unsigned char>(format[next]) & 0xC0) == 0x80) ++next;
                if (c == '\\') sections.back().push_back({Kind::Literal, format.substr(end, next - end)});
                if (c == '_') sections.back().push_back({Kind::Literal, " "});
                end = next;
            }
            i = end;
            continue;
        }
        if (c == '[') {
            const auto closing = format.find(']', end);
            if (closing == format.npos) break;
            const auto body = format.substr(end, closing - end);
            if (body.starts_with('$')) {
                const auto symbol = body.substr(1, body.find('-') == body.npos ? body.size() : body.find('-') - 1);
                sections.back().push_back({Kind::Literal, symbol});
            } else if (!body.empty() && std::string_view("hms").find(lower(body.front())) != body.npos
                       && std::all_of(body.begin(), body.end(), [&](char x) { return lower(x) == lower(body.front()); })) {
                sections.back().push_back({Kind::Elapsed, body});
            } else if (!body.empty() && (body.front() == '<' || body.front() == '>' || body.front() == '=')) {
                sections.back().push_back({Kind::Condition, body});
            }
            i = closing + 1;
            continue;
        }
        if (iequal(format.substr(i, 7), "general")) {
            sections.back().push_back({Kind::General, format.substr(i, 7)});
            i += 7;
            continue;
        }
        if (iequal(format.substr(i, 5), "am/pm") || iequal(format.substr(i, 3), "a/p")) {
            end = i + (iequal(format.substr(i, 5), "am/pm") ? 5 : 3);
            kind = Kind::Period;
        } else if (std::string_view("ymdhs").find(lower(c)) != format.npos) {
            while (end < format.size() && lower(format[end]) == lower(c)) ++end;
            kind = Kind::Date;
        }
        sections.back().push_back({kind, format.substr(start, end - start)});
        i = end;
    }
}

bool meets(std::string_view condition, double value) {
    const auto op = condition.substr(0, condition.size() >= 2
        && (condition[1] == '=' || condition[1] == '>') ? 2 : 1);
    const auto boundary = number(condition.substr(op.size()));
    if (!boundary) return false;
    if (op == "<") return value < *boundary;
    if (op == "<=") return value <= *boundary;
    if (op == ">") return value > *boundary;
    if (op == ">=") return value >= *boundary;
    if (op == "<>") return value != *boundary;
    return value == *boundary;
}

const Pattern* section(const std::vector<Pattern>& sections, double value, bool& negative) {
    const auto count = std::min<std::size_t>(sections.size(), 3);
    const auto condition = [](const Pattern& tokens) {
        return std::find_if(tokens.begin(), tokens.end(), [](const Token& t) { return t.kind == Kind::Condition; });
    };
    if (std::any_of(sections.begin(), sections.begin() + static_cast<std::ptrdiff_t>(count),
                    [&](const Pattern& tokens) { return condition(tokens) != tokens.end(); })) {
        for (std::size_t i = 0; i < count; ++i) {
            const auto found = condition(sections[i]);
            if (found == sections[i].end() || meets(found->text, value)) {
                negative = value < 0 && i == 0;
                return &sections[i];
            }
        }
        return nullptr;
    }
    negative = value < 0 && count == 1;
    return &sections[value < 0 && count > 1 ? 1 : value == 0 && count > 2 ? 2 : 0];
}

bool dateKind(const Token& token) {
    return token.kind == Kind::Date || token.kind == Kind::Elapsed;
}

std::string padded(std::int64_t value, int count) { return std::format("{:0{}}", value, count); }

std::string dateDisplay(double value, const Pattern& pattern, bool date1904) {
    using namespace std::chrono;
    if (value < 0 || value >= 2958466) return {};
    int fraction = 0;
    bool hasSeconds = false;
    bool hasMinutes = false;
    bool hasHours = false;
    bool period = false;
    for (std::size_t i = 0; i < pattern.size(); ++i) {
        const auto& token = pattern[i];
        period |= token.kind == Kind::Period;
        if (!dateKind(token)) continue;
        const char code = lower(token.text.front());
        hasSeconds |= code == 's';
        hasMinutes |= code == 'm' && token.text.size() < 3;
        hasHours |= code == 'h';
        if (code == 's' && i + 2 < pattern.size() && pattern[i + 1].kind == Kind::Pattern && pattern[i + 1].text == ".") {
            for (auto j = i + 2; j < pattern.size() && pattern[j].kind == Kind::Pattern && pattern[j].text == "0"; ++j) ++fraction;
        }
    }
    fraction = std::min(fraction, 6);
    const auto scale = static_cast<std::int64_t>(std::pow(10, fraction));
    auto ticks = static_cast<std::int64_t>(std::llround(value * 86400 * static_cast<double>(scale)));
    if (!hasSeconds && (hasHours || period)) {
        const auto unit = hasMinutes ? 60 : 3600;
        ticks = static_cast<std::int64_t>(std::llround(value * 86400 / unit)) * unit;
    }
    auto serial = static_cast<std::int64_t>(std::floor(value));
    if (hasSeconds || hasHours) serial = ticks / scale / 86400;
    const auto fullSeconds = ticks / scale;
    const auto hour = fullSeconds / 3600 % 24;
    const auto minute = fullSeconds / 60 % 60;
    const auto second = fullSeconds % 60;
    const auto start = date1904 ? sys_days{1904y / January / 1} : sys_days{1899y / December / 31};
    const auto day = start + days{serial - (!date1904 && serial >= 60 ? 1 : 0)};
    const year_month_day calendar{day};
    const auto y = static_cast<int>(calendar.year());
    if (y > 9999) return {};
    const auto m = static_cast<unsigned>(calendar.month());
    const bool leapBug = !date1904 && serial == 60;
    const auto d = leapBug ? 29u : static_cast<unsigned>(calendar.day());
    static constexpr std::array<std::string_view, 12> months{
        "January","February","March","April","May","June","July","August","September","October","November","December"};
    static constexpr std::array<std::string_view, 7> weekdays{
        "Sunday","Monday","Tuesday","Wednesday","Thursday","Friday","Saturday"};
    std::string out;
    char previous = '\0';
    for (std::size_t i = 0; i < pattern.size(); ++i) {
        const auto& token = pattern[i];
        const auto width = static_cast<int>(token.text.size());
        if (token.kind == Kind::Period) {
            const auto p = hour >= 12 ? token.text.find('/') + 1 : 0;
            out += token.text.substr(p, token.text.find('/'));
        } else if (dateKind(token)) {
            const auto code = lower(token.text.front());
            if (token.kind == Kind::Elapsed) out += padded(fullSeconds / (code == 'h' ? 3600 : code == 'm' ? 60 : 1), width);
            else if (code == 'y') out += width <= 2 ? padded(y % 100, 2) : padded(y, 4);
            else if (code == 'd') {
                if (width < 3) out += padded(d, width);
                else out += weekdays[weekday{day + days{leapBug ? 1 : 0}}.c_encoding()].substr(0, width == 3 ? 3 : 9);
            } else if (code == 'h') out += padded(period ? (hour + 11) % 12 + 1 : hour, width);
            else if (code == 's') out += padded(second, width);
            else {
                auto following = i + 1;
                while (following < pattern.size() && !dateKind(pattern[following])) ++following;
                const bool minutes = previous == 'h' || (following < pattern.size() && lower(pattern[following].text.front()) == 's');
                if (width >= 3) out += months[m - 1].substr(0, width == 3 ? 3 : width == 5 ? 1 : 9);
                else out += padded(minutes ? minute : m, width);
            }
            previous = code;
        } else if (token.kind == Kind::Pattern && token.text == "." && previous == 's' && fraction
                   && i + 1 < pattern.size() && pattern[i + 1].text == "0") {
            out += "." + padded(ticks % scale, fraction);
            while (i + 1 < pattern.size() && pattern[i + 1].kind == Kind::Pattern && pattern[i + 1].text == "0") ++i;
        } else if (token.kind != Kind::Condition) {
            out += token.text;
        }
    }
    return out;
}

bool digitPattern(const Token& token) {
    return token.kind == Kind::Pattern && std::string_view("0#?").find(token.text) != std::string_view::npos;
}

std::string rounded(std::string_view text) {
    if (text.find_first_of(".eE") == text.npos || std::count_if(text.begin(), text.end(), [](char c) { return c >= '0' && c <= '9'; }) <= 15) return std::string(text);
    const auto value = number(text);
    return value ? std::format("{:.15g}", *value) : std::string(text);
}

std::string literal(const Pattern& pattern, std::size_t first, std::size_t last) {
    std::string out;
    for (auto i = first; i < last; ++i) {
        if (pattern[i].kind != Kind::Condition) out += pattern[i].text;
    }
    return out;
}

std::optional<std::string> decimalDisplay(std::string_view source, double value, const Pattern& pattern, bool negative) {
    if (std::any_of(pattern.begin(), pattern.end(), [](const Token& token) { return token.kind == Kind::General; })) {
        if (source.starts_with('-') || source.starts_with('+')) source.remove_prefix(1);
        std::string out = negative ? "-" : "";
        for (const auto& token : pattern) {
            if (token.kind == Kind::General) out += rounded(source);
            else if (token.kind != Kind::Condition) out += token.text;
        }
        return out;
    }
    const auto firstIt = std::find_if(pattern.begin(), pattern.end(), digitPattern);
    if (firstIt == pattern.end()) return literal(pattern, 0, pattern.size());
    const auto first = static_cast<std::size_t>(firstIt - pattern.begin());
    auto last = first;
    for (auto i = first; i < pattern.size(); ++i) if (digitPattern(pattern[i])) last = i;
    auto end = last + 1;
    while (end < pattern.size() && pattern[end].kind == Kind::Pattern && pattern[end].text == ",") {
        value /= 1000;
        ++end;
    }
    for (const auto& token : pattern) if (token.kind == Kind::Pattern && token.text == "%") value *= 100;
    if (!std::isfinite(value)) return {};
    std::string mask;
    for (auto i = first; i <= last; ++i) {
        if (pattern[i].kind != Kind::Pattern || std::string_view("0#?,.eE+-").find(pattern[i].text) == source.npos) return {};
        mask += pattern[i].text;
    }
    const auto exponent = mask.find_first_of("eE");
    const std::string_view mantissa = std::string_view(mask).substr(0, exponent);
    const auto dot = mantissa.find('.');
    const auto before = mantissa.substr(0, dot);
    const auto after = dot == mantissa.npos ? ""sv : mantissa.substr(dot + 1);
    if (before.find_first_not_of("0#?,") != before.npos || after.find_first_not_of("0#?") != after.npos || after.size() > 30) return {};
    std::string formatted;
    if (exponent != mask.npos) {
        auto ex = std::string_view(mask).substr(exponent + 1);
        if (ex.empty()) return {};
        const bool plus = ex.front() == '+';
        if (ex.front() == '+' || ex.front() == '-') ex.remove_prefix(1);
        if (ex.empty() || ex.find_first_not_of('0') != ex.npos) return {};
        const auto sci = std::format("{:.{}e}", value, static_cast<int>(after.size()));
        const auto e = sci.find('e');
        const auto power = number(std::string_view(sci).substr(e + 1));
        if (!power) return {};
        const auto n = static_cast<std::int64_t>(*power);
        formatted = sci.substr(0, e) + mask[exponent];
        if (n < 0 || plus) formatted += n < 0 ? '-' : '+';
        formatted += padded(std::abs(n), static_cast<int>(ex.size()));
    } else {
        const auto plain = source.starts_with('-') || source.starts_with('+') ? source.substr(1) : source;
        const bool unscaled = end == last + 1 && std::none_of(pattern.begin(), pattern.end(),
            [](const Token& t) { return t.kind == Kind::Pattern && t.text == "%"; });
        const auto exactInteger = unscaled && plain.find_first_not_of("0123456789") == plain.npos && !plain.empty();
        if (exactInteger) {
            const auto nonzero = plain.find_first_not_of('0');
            formatted = nonzero == plain.npos ? "0" : std::string(plain.substr(nonzero));
            if (!after.empty()) formatted += "." + std::string(after.size(), '0');
        } else {
            formatted = std::format("{:.{}f}", value, static_cast<int>(after.size()));
        }
        const auto decimal = formatted.find('.');
        auto whole = formatted.substr(0, decimal);
        const auto mandatory = static_cast<std::size_t>(std::count(before.begin(), before.end(), '0'));
        if (whole == "0" && mandatory == 0) whole.clear();
        if (whole.size() < mandatory) whole.insert(0, mandatory - whole.size(), '0');
        if (before.find(',') != before.npos) {
            for (auto i = whole.size(); i > 3;) { i -= 3; whole.insert(i, 1, ','); }
        }
        auto fractional = decimal == formatted.npos ? std::string{} : formatted.substr(decimal + 1);
        while (!fractional.empty() && fractional.back() == '0' && after[fractional.size() - 1] == '#') fractional.pop_back();
        for (auto i = fractional.size(); i > 0 && after[i - 1] == '?' && fractional[i - 1] == '0'; --i) fractional[i - 1] = ' ';
        formatted = std::move(whole);
        if (!fractional.empty()) formatted += "." + fractional;
    }
    return (negative ? "-" : "") + literal(pattern, 0, first) + formatted + literal(pattern, end, pattern.size());
}

int hex(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    c = lower(c);
    return c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
}

int escaped(std::string_view text) {
    if (text.size() < 7 || !text.starts_with("_x") || text[6] != '_') return -1;
    int code = 0;
    for (std::size_t i = 2; i < 6; ++i) {
        const auto digit = hex(text[i]);
        if (digit < 0) return -1;
        code = code * 16 + digit;
    }
    return code;
}

void utf8(std::string& out, unsigned code) {
    const auto put = [&](unsigned byte) { out += static_cast<char>(byte); };
    if (code < 0x80) put(code);
    else if (code < 0x800) {
        put(0xC0 | code >> 6);
        put(0x80 | (code & 63));
    } else if (code < 0x10000) {
        put(0xE0 | code >> 12);
        put(0x80 | ((code >> 6) & 63));
        put(0x80 | (code & 63));
    } else {
        put(0xF0 | code >> 18);
        put(0x80 | ((code >> 12) & 63));
        put(0x80 | ((code >> 6) & 63));
        put(0x80 | (code & 63));
    }
}

}

std::string displayNumber(std::string_view text, std::string_view format, bool date1904, Work& work) {
    if (format == "@") return std::string(text);
    if (text.empty() || iequal(format, "General")) return rounded(text);
    const auto value = number(text);
    if (!format.empty() && value && format.size() <= 1024) {
        std::vector<Pattern> sections;
        tokenize(format, sections);
        bool negative = false;
        const auto* tokens = section(sections, *value, negative);
        if (!tokens) return std::string(text);
        if (tokens->empty()) return {};
        if (std::any_of(tokens->begin(), tokens->end(), dateKind)) {
            if (*value >= 0) {
                auto formatted = dateDisplay(*value, *tokens, date1904);
                if (!formatted.empty()) return formatted;
            }
        } else if (const auto formatted = decimalDisplay(text, std::abs(*value), *tokens, negative)) {
            return *formatted;
        }
    }
    work.notice("notice.sheets.number_format");
    return std::string(text);
}

std::string ooxmlText(std::string_view text) {
    std::string result;
    result.reserve(text.size());
    for (std::size_t i = 0; i < text.size(); ++i) {
        const auto c = static_cast<unsigned char>(text[i]);
        if (c == '_' && escaped(text.substr(i)) >= 0) result += "_x005F_";
        else if (c < 32 && c != '\t' && c != '\n') result += std::format("_x{:04X}_", c);
        else result += static_cast<char>(c);
    }
    return result;
}

std::string decodeOoxml(std::string_view text) {
    std::string result;
    result.reserve(text.size());
    while (!text.empty()) {
        auto code = escaped(text);
        if (code < 0) {
            result += text.front();
            text.remove_prefix(1);
            continue;
        }
        text.remove_prefix(7);
        if (code >= 0xD800 && code <= 0xDBFF) {
            const auto trail = escaped(text);
            if (trail >= 0xDC00 && trail <= 0xDFFF) {
                code = 0x10000 + (code - 0xD800) * 1024 + trail - 0xDC00;
                text.remove_prefix(7);
            } else code = 0xFFFD;
        } else if (code >= 0xDC00 && code <= 0xDFFF) code = 0xFFFD;
        utf8(result, static_cast<unsigned>(code));
    }
    return result;
}

}

