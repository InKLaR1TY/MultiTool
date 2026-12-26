#include "json.h"
#include "strings.h"

#include <charconv>
#include <cmath>
#include <unordered_set>

namespace mt {

bool Json::asBool(bool fallback) const {
    const auto value = std::get_if<bool>(&value_);
    return value ? *value : fallback;
}

std::int64_t Json::asInt(std::int64_t fallback) const {
    const auto value = std::get_if<std::int64_t>(&value_);
    return value ? *value : fallback;
}

double Json::asDouble(double fallback) const {
    if (isInt()) return static_cast<double>(asInt());
    const auto value = std::get_if<double>(&value_);
    return value ? *value : fallback;
}

const std::string& Json::asString() const {
    static const std::string empty;
    const auto value = std::get_if<std::string>(&value_);
    return value ? *value : empty;
}

const Json::Array& Json::asArray() const {
    static const Array empty;
    const auto value = std::get_if<Array>(&value_);
    return value ? *value : empty;
}

const Json::Object& Json::asObject() const {
    static const Object empty;
    const auto value = std::get_if<Object>(&value_);
    return value ? *value : empty;
}

const Json* Json::find(std::string_view key) const {
    for (const auto& [name, value] : asObject()) {
        if (name == key) return &value;
    }
    return nullptr;
}

Json* Json::find(std::string_view key) {
    return const_cast<Json*>(std::as_const(*this).find(key));
}

const Json& Json::operator[](std::string_view key) const {
    static const Json missing;
    const auto value = find(key);
    return value ? *value : missing;
}

Json& Json::operator[](std::string_view key) {
    if (isNull()) value_ = Object{};
    auto& object = asObject();
    if (auto value = find(key)) return *value;
    return object.emplace_back(std::string(key), Json{}).second;
}

namespace {

constexpr int maxDepth = 64;

class Parser {
public:
    explicit Parser(std::string_view text) : text_(text) {}

    Json parse() {
        auto result = value(0);
        skipSpace();
        if (position_ != text_.size()) fail("Trailing data");
        return result;
    }

private:
    [[noreturn]] void fail(const char* message) const {
        throw std::invalid_argument(std::string(message) + " at byte " + std::to_string(position_));
    }

    char peek() const {
        return position_ < text_.size() ? text_[position_] : '\0';
    }

    char next() {
        if (position_ == text_.size()) fail("Unexpected end");
        return text_[position_++];
    }

    bool take(char wanted) {
        if (peek() != wanted) return false;
        ++position_;
        return true;
    }

    void skipSpace() {
        while (peek() == ' ' || peek() == '\t' || peek() == '\r' || peek() == '\n') ++position_;
    }

    void expect(char wanted) {
        if (!take(wanted)) fail("Unexpected character");
    }

    void literal(std::string_view word) {
        if (!text_.substr(position_).starts_with(word)) fail("Invalid literal");
        position_ += word.size();
    }

    Json value(int depth) {
        skipSpace();
        switch (peek()) {
        case 'n': literal("null"); return nullptr;
        case 't': literal("true"); return true;
        case 'f': literal("false"); return false;
        case '"': return string();
        case '[':
            if (depth == maxDepth) fail("Nesting limit exceeded");
            return array(depth + 1);
        case '{':
            if (depth == maxDepth) fail("Nesting limit exceeded");
            return object(depth + 1);
        default:
            if (peek() == '-' || digit(peek())) return number();
            fail("Expected a JSON value");
        }
    }

    Json array(int depth) {
        expect('[');
        Json::Array result;
        skipSpace();
        if (take(']')) return result;
        do {
            result.push_back(value(depth));
            skipSpace();
        } while (take(','));
        expect(']');
        return result;
    }

    Json object(int depth) {
        expect('{');
        Json::Object result;
        std::unordered_set<std::string> keys;
        skipSpace();
        if (take('}')) return result;
        do {
            skipSpace();
            auto key = string();
            if (!keys.insert(key).second) fail("Duplicate object key");
            skipSpace();
            expect(':');
            result.emplace_back(std::move(key), value(depth));
            skipSpace();
        } while (take(','));
        expect('}');
        return result;
    }

    unsigned int hexCodeUnit() {
        unsigned int result = 0;
        for (int i = 0; i < 4; ++i) {
            const char ch = next();
            result <<= 4;
            if (ch >= '0' && ch <= '9') result += static_cast<unsigned int>(ch - '0');
            else if (ch >= 'a' && ch <= 'f') result += static_cast<unsigned int>(ch - 'a' + 10);
            else if (ch >= 'A' && ch <= 'F') result += static_cast<unsigned int>(ch - 'A' + 10);
            else fail("Invalid Unicode escape");
        }
        return result;
    }

    void unicodeEscape(std::string& result) {
        const auto first = hexCodeUnit();
        std::wstring units(1, static_cast<wchar_t>(first));
        if (first >= 0xD800 && first <= 0xDBFF) {
            expect('\\');
            expect('u');
            const auto low = hexCodeUnit();
            if (low < 0xDC00 || low > 0xDFFF) fail("Invalid surrogate pair");
            units.push_back(static_cast<wchar_t>(low));
        }
        const auto encoded = wideToUtf8(units);
        if (!encoded) fail("Invalid Unicode escape");
        result.append(*encoded);
    }

    std::string string() {
        expect('"');
        std::string result;
        for (char ch = next(); ch != '"'; ch = next()) {
            if (static_cast<unsigned char>(ch) < 0x20) fail("Control character in string");
            if (ch != '\\') {
                result += ch;
                continue;
            }
            switch (next()) {
            case '"': result += '"'; break;
            case '\\': result += '\\'; break;
            case '/': result += '/'; break;
            case 'b': result += '\b'; break;
            case 'f': result += '\f'; break;
            case 'n': result += '\n'; break;
            case 'r': result += '\r'; break;
            case 't': result += '\t'; break;
            case 'u': unicodeEscape(result); break;
            default: fail("Invalid string escape");
            }
        }
        return result;
    }

    static bool digit(char ch) {
        return ch >= '0' && ch <= '9';
    }

    void digits() {
        if (!digit(peek())) fail("Expected a digit");
        do {
            ++position_;
        } while (digit(peek()));
    }

    Json number() {
        const auto start = position_;
        take('-');
        if (take('0')) {
            if (digit(peek())) fail("Unexpected leading zero");
        } else {
            digits();
        }
        bool real = take('.');
        if (real) digits();
        if (take('e') || take('E')) {
            real = true;
            if (!take('+')) take('-');
            digits();
        }
        const char* begin = text_.data() + start;
        const char* end = text_.data() + position_;
        if (real) {
            double result = 0;
            if (std::from_chars(begin, end, result).ec != std::errc{} || !std::isfinite(result)) {
                fail("Real number out of range");
            }
            return result;
        }
        std::int64_t result = 0;
        if (std::from_chars(begin, end, result).ec != std::errc{}) fail("Integer out of range");
        return result;
    }

    std::string_view text_;
    std::size_t position_ = 0;
};

class Writer {
public:
    explicit Writer(int indent) : indent_(indent) {}

    std::string dump(const Json& json) {
        put(json, 0);
        return std::move(output_);
    }

private:
    void line(int depth) {
        if (indent_ < 0) return;
        output_ += '\n';
        output_.append(static_cast<std::size_t>(depth) * static_cast<std::size_t>(indent_), ' ');
    }

    void string(std::string_view value) {
        if (!utf8ToWide(value)) throw std::invalid_argument("Invalid UTF-8");
        constexpr std::string_view hex = "0123456789abcdef";
        output_ += '"';
        for (char ch : value) {
            switch (ch) {
            case '"': output_ += "\\\""; break;
            case '\\': output_ += "\\\\"; break;
            case '\b': output_ += "\\b"; break;
            case '\f': output_ += "\\f"; break;
            case '\n': output_ += "\\n"; break;
            case '\r': output_ += "\\r"; break;
            case '\t': output_ += "\\t"; break;
            default: {
                const auto byte = static_cast<unsigned char>(ch);
                if (byte < 0x20) {
                    output_ += "\\u00";
                    output_ += hex[byte >> 4];
                    output_ += hex[byte & 0x0F];
                } else {
                    output_ += ch;
                }
                break;
            }
            }
        }
        output_ += '"';
    }

    void real(double value) {
        if (!std::isfinite(value)) throw std::invalid_argument("Non-finite JSON number");
        char buffer[64];
        const auto result = std::to_chars(buffer, buffer + sizeof(buffer), value, std::chars_format::general);
        if (result.ec != std::errc{}) throw std::invalid_argument("Cannot format JSON number");
        const std::string_view formatted(buffer, static_cast<std::size_t>(result.ptr - buffer));
        output_ += formatted;
        if (formatted.find_first_of(".eE") == std::string_view::npos) output_ += ".0";
    }

    void put(const Json& value, int depth) {
        if (value.isNull()) output_ += "null";
        else if (value.isBool()) output_ += value.asBool() ? "true" : "false";
        else if (value.isInt()) output_ += std::to_string(value.asInt());
        else if (value.isDouble()) real(value.asDouble());
        else if (value.isString()) string(value.asString());
        else if (value.isArray()) sequence(value.asArray(), depth, '[', ']', [&](const auto& item) {
            put(item, depth + 1);
        });
        else sequence(value.asObject(), depth, '{', '}', [&](const auto& item) {
            string(item.first);
            output_ += indent_ < 0 ? ":" : ": ";
            put(item.second, depth + 1);
        });
    }

    template<class Range, class Output>
    void sequence(const Range& values, int depth, char open, char close, Output write) {
        if (depth == maxDepth) throw std::invalid_argument("Nesting limit exceeded");
        output_ += open;
        bool first = true;
        for (const auto& item : values) {
            if (!first) output_ += ',';
            first = false;
            line(depth + 1);
            write(item);
        }
        if (!first) line(depth);
        output_ += close;
    }

    int indent_;
    std::string output_;
};

}

std::optional<Json> parseJson(std::string_view text, std::string* error) {
    if (error) error->clear();
    if (!utf8ToWide(text)) {
        if (error) *error = "Invalid UTF-8";
        return std::nullopt;
    }
    try {
        return Parser(text).parse();
    } catch (const std::invalid_argument& failure) {
        if (error) *error = failure.what();
        return std::nullopt;
    }
}

std::string dumpJson(const Json& json, int indent) {
    return Writer(indent).dump(json);
}

}
