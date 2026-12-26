#pragma once

#include "data.h"

#include <algorithm>
#include <map>
#include <set>
#include <type_traits>

namespace mt::data::detail {

using namespace std::string_view_literals;

struct Failure { std::string_view key; };

[[noreturn]] inline void fail(std::string_view key = "error.data.syntax") { throw Failure{key}; }

struct Work {
    std::stop_token stop;
    std::size_t items = 0;
    std::size_t bytes = 0;
    std::vector<Notice> notices;

    void check() const {
        if (stop.stop_requested()) fail("error.data.cancelled");
    }

    void count(std::size_t amount = 1) {
        check();
        if (amount > maxItems - items) fail("error.data.limit");
        items += amount;
    }

    void charge(std::size_t amount) {
        if (amount > maxBytes - bytes) fail("error.data.limit");
        bytes += amount;
    }

    void notice(std::string_view key) {
        if (std::none_of(notices.begin(), notices.end(), [key](const Notice& n) { return n.key == key; })) {
            notices.push_back({key, {}});
        }
    }
};

template<class T, class F>
Result<T> guard(std::stop_token stop, F run) noexcept {
    try {
        Work work{stop, 0, 0, {}};
        work.check();
        T value = run(work);
        work.check();
        return {std::move(value), {}, std::move(work.notices)};
    } catch (const Failure& error) {
        return {{}, error.key, {}};
    } catch (...) {
        return {{}, "error.data.resource", {}};
    }
}

inline void depthLimit(std::size_t depth) {
    if (depth > maxDepth) fail("error.data.depth");
}

inline bool digit(char c) { return c >= '0' && c <= '9'; }
inline bool alpha(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
inline bool horizontal(char c) { return c == ' ' || c == '\t'; }
inline bool space(char c) { return horizontal(c) || c == '\n' || c == '\r'; }

inline std::string_view trim(std::string_view str) {
    while (!str.empty() && horizontal(str.front())) str.remove_prefix(1);
    while (!str.empty() && horizontal(str.back())) str.remove_suffix(1);
    return str;
}

struct Lines {
    std::string_view rest;

    bool next(std::string_view& line) {
        if (rest.empty()) return false;
        const auto end = rest.find_first_of("\r\n");
        line = rest.substr(0, end);
        if (end == rest.npos) rest = {};
        else rest.remove_prefix(end + (rest.substr(end).starts_with("\r\n") ? 2 : 1));
        return true;
    }
};

struct Cursor {
    std::string_view rest;
    Work& work;

    char peek() const { return rest.empty() ? '\0' : rest.front(); }

    char take() {
        if (rest.empty()) fail();
        if ((rest.size() & 4095) == 0) work.check();
        const auto c = rest.front();
        rest.remove_prefix(1);
        return c;
    }

    bool eat(std::string_view text) {
        if (!rest.starts_with(text)) return false;
        rest.remove_prefix(text.size());
        return true;
    }

    void expect(std::string_view text) {
        if (!eat(text)) fail();
    }

    void ws() {
        while (space(peek())) take();
    }
};

struct Sink {
    std::string text;

    void add(std::string_view str) {
        if (str.size() > maxBytes - text.size()) fail("error.data.limit");
        text.append(str);
    }

    void put(char c) { add(std::string_view(&c, 1)); }
};

struct Members {
    Value::Object values;
    std::set<std::string, std::less<>> keys;

    void add(std::string key, Value value) {
        if (!keys.insert(key).second) fail("error.data.duplicate_key");
        values.emplace_back(std::move(key), std::move(value));
    }
};

std::string_view inputText(std::string_view text, Work& work);
void validateText(std::string_view text, Work& work);
void validateValue(const Value& value, Work& work, std::size_t depth = 1);
void utf8(std::string& out, unsigned codepoint);
std::string quoted(Cursor& cursor, char quote, Format format);
void quote(Sink& out, std::string_view text, Format format, Work& work);
bool decimal(std::string_view text, bool loose = false);
bool tomlNumber(std::string_view text);
bool yamlNumber(std::string_view text);
bool dateTime(std::string_view text);
std::string numberText(const Number& value, Format format, Work& work);
void appendEscape(Cursor& cursor, std::string& out, Format format);
Value readYaml(std::string_view input, Work& work);
Value readToml(std::string_view input, Work& work);
Value readIni(std::string_view input, Work& work);
Value readXml(std::string_view input, Work& work);
void writeToml(const Value& value, Sink& out, Work& work);
void writeIni(const Value& value, Sink& out, Work& work);
void writeXml(const Value& value, Sink& out, Work& work);

}
