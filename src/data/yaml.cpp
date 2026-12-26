#include "detail.h"

namespace mt::data::detail {

namespace {

bool yamlSpecial(char c) { return c == '&' || c == '*' || c == '!'; }

bool yamlComment(std::string_view text, std::size_t index) {
    return text[index] == '#' && (index == 0 || space(text[index - 1]));
}

bool yamlColon(std::string_view text, std::size_t index) {
    return text[index] == ':' && (index + 1 == text.size() ||
                                  space(text[index + 1]) || ",[]{}"sv.find(text[index + 1]) != text.npos);
}

std::string_view yamlField(std::string_view line, Work& work, bool findColon) {
    Cursor cursor{line, work};
    bool tokenStart = true;
    while (!cursor.rest.empty()) {
        const char c = cursor.peek();
        const auto offset = line.size() - cursor.rest.size();
        if (yamlComment(line, offset)) {
            work.notice("notice.data.metadata_loss");
            return line.substr(0, offset);
        }
        if (findColon && yamlColon(line, offset)) return line.substr(0, offset);
        if (tokenStart && (c == '"' || c == '\'')) {
            quoted(cursor, c, Format::Yaml);
            tokenStart = false;
            continue;
        }
        tokenStart = c == '[' || c == '{' || c == ',' || (c == ':' && yamlColon(line, offset)) ||
                     (horizontal(c) && tokenStart);
        cursor.take();
    }
    return line;
}

Value yamlScalar(std::string_view text) {
    if (text.empty() || text == "~" || text == "null" || text == "Null" || text == "NULL") return {};
    if (text == "true" || text == "True" || text == "TRUE") return {true};
    if (text == "false" || text == "False" || text == "FALSE") return {false};
    if (yamlNumber(text)) return {Number{std::string(text), decimal(text) ? Number::Syntax::Decimal : Number::Syntax::Yaml}};
    return {std::string(text)};
}

std::string yamlKey(Cursor& cursor) {
    cursor.ws();
    if (yamlSpecial(cursor.peek())) fail("error.data.yaml_anchor");
    if (cursor.peek() == '\'' || cursor.peek() == '"') return quoted(cursor, cursor.peek(), Format::Yaml);
    const auto original = cursor.rest;
    while (!cursor.rest.empty() && !yamlColon(cursor.rest, 0)) {
        if (",[]{}"sv.find(cursor.peek()) != std::string_view::npos) fail();
        cursor.take();
    }
    const auto key = trim(original.substr(0, original.size() - cursor.rest.size()));
    if (key.empty()) fail();
    if (key == "<<") fail("error.data.yaml_anchor");
    return std::string(key);
}

void yamlSpace(Cursor& cursor) {
    cursor.ws();
    while (cursor.peek() == '#') {
        cursor.work.notice("notice.data.metadata_loss");
        while (!cursor.rest.empty() && cursor.peek() != '\n' && cursor.peek() != '\r') cursor.take();
        cursor.ws();
    }
}

Value flowYaml(Cursor& cursor, std::size_t depth) {
    depthLimit(depth);
    cursor.work.count();
    yamlSpace(cursor);
    if (yamlSpecial(cursor.peek())) fail("error.data.yaml_anchor");
    if (cursor.peek() == '\'' || cursor.peek() == '"') return {quoted(cursor, cursor.peek(), Format::Yaml)};
    if (cursor.eat("{")) {
        Members result;
        yamlSpace(cursor);
        while (!cursor.eat("}")) {
            auto key = yamlKey(cursor);
            yamlSpace(cursor);
            cursor.expect(":");
            result.add(std::move(key), flowYaml(cursor, depth + 1));
            yamlSpace(cursor);
            if (!cursor.eat(",")) {
                cursor.expect("}");
                break;
            }
            yamlSpace(cursor);
        }
        return {std::move(result.values)};
    }
    if (cursor.eat("[")) {
        Value::Array result;
        yamlSpace(cursor);
        while (!cursor.eat("]")) {
            if (cursor.peek() == ',') fail();
            result.push_back(flowYaml(cursor, depth + 1));
            yamlSpace(cursor);
            if (!cursor.eat(",")) {
                cursor.expect("]");
                break;
            }
            yamlSpace(cursor);
        }
        return {std::move(result)};
    }
    const auto original = cursor.rest;
    while (!cursor.rest.empty() && "[],{}\r\n"sv.find(cursor.peek()) == std::string_view::npos) {
        const auto offset = original.size() - cursor.rest.size();
        if (yamlComment(original, offset)) break;
        if (yamlColon(original, offset)) fail();
        cursor.take();
    }
    return yamlScalar(trim(original.substr(0, original.size() - cursor.rest.size())));
}

struct YamlLine {
    std::string_view raw;
    std::size_t indent;
    bool terminated;
};

bool yamlDash(std::string_view line) {
    return line.starts_with('-') && (line.size() == 1 || horizontal(line[1]));
}

class YamlReader {
public:
    explicit YamlReader(Work& work) : work_(work) {}

    Value read(std::string_view input) {
        input_ = input;
        Lines lines{input};
        while (!lines.rest.empty()) {
            work_.check();
            const auto end = lines.rest.find_first_of("\r\n");
            std::string_view line;
            lines.next(line);
            const auto first = line.find_first_not_of(' ');
            lines_.push_back({line, first == line.npos ? line.size() : first, end != line.npos});
            if (lines_.size() > maxItems) fail("error.data.limit");
        }
        skip();
        if (at_ == lines_.size()) return {};
        if (line() == "---") {
            ++at_;
            skip();
        }
        if (at_ == lines_.size() || line() == "...") {
            if (at_ != lines_.size()) ++at_;
            skip();
            if (at_ != lines_.size()) fail();
            return {};
        }
        auto value = node(indent(), 1);
        skip();
        if (at_ != lines_.size() && indent() == 0 && line() == "...") {
            ++at_;
            skip();
        }
        if (at_ != lines_.size()) fail();
        return value;
    }

private:
    std::string_view input_;
    std::vector<YamlLine> lines_;
    std::size_t at_ = 0;
    Work& work_;

    std::size_t indent() const { return lines_[at_].indent; }

    std::string_view line() const {
        auto text = lines_[at_].raw.substr(indent());
        if (text.starts_with('\t')) fail();
        return trim(yamlField(text, work_, false));
    }

    void skip() {
        while (at_ < lines_.size()) {
            work_.check();
            const auto text = trim(lines_[at_].raw);
            if (!text.empty() && !text.starts_with('#')) break;
            if (text.starts_with('#')) work_.notice("notice.data.metadata_loss");
            ++at_;
        }
    }

    Value node(std::size_t width, std::size_t depth) {
        depthLimit(depth);
        const auto text = line();
        if (yamlDash(text)) return sequence(width, depth, {});
        if (!text.starts_with('[') && !text.starts_with('{') && pair(text)) {
            return mapping(width, depth, {});
        }
        ++at_;
        return inlineValue(text, width, depth);
    }

    bool pair(std::string_view text) const {
        const auto field = yamlField(text, work_, true);
        return field.size() < text.size() && text[field.size()] == ':';
    }

    Value inlineValue(std::string_view text, std::size_t parent, std::size_t depth) {
        depthLimit(depth);
        if (text.starts_with('|') || text.starts_with('>')) {
            work_.count();
            return {block(text, parent)};
        }
        if (text.starts_with('[') || text.starts_with('{')) {
            const auto begin = static_cast<std::size_t>(text.data() - input_.data());
            Cursor cursor{input_.substr(begin), work_};
            auto value = flowYaml(cursor, depth);
            const auto end = cursor.rest.data();
            while (at_ < lines_.size() && lines_[at_].raw.data() < end) ++at_;
            std::string_view tail;
            Lines{cursor.rest}.next(tail);
            tail = trim(tail);
            if (!tail.empty() && !tail.starts_with('#')) fail();
            if (tail.starts_with('#')) work_.notice("notice.data.metadata_loss");
            return value;
        }
        if (text.starts_with('"') || text.starts_with('\'')) {
            Cursor cursor{text, work_};
            auto value = flowYaml(cursor, depth);
            yamlSpace(cursor);
            if (!cursor.rest.empty()) fail();
            return value;
        }
        if (!text.empty() && yamlSpecial(text.front())) fail("error.data.yaml_anchor");
        if (text.starts_with('%') || text == "---" || text == "..." || pair(text)) fail();
        work_.count();
        return yamlScalar(text);
    }

    Value child(std::size_t parent, std::size_t depth, bool indentless = false) {
        depthLimit(depth);
        skip();
        if (at_ < lines_.size() && (indent() > parent || (indentless && indent() == parent && yamlDash(line())))) {
            return node(indent(), depth);
        }
        work_.count();
        return {};
    }

    Value mapping(std::size_t width, std::size_t depth, std::string_view first) {
        depthLimit(depth);
        work_.count();
        Members result;
        if (!first.empty()) addPair(result, first, width, depth);
        while (at_ < lines_.size()) {
            skip();
            if (at_ == lines_.size() || indent() != width || !pair(line())) break;
            const auto text = line();
            ++at_;
            addPair(result, text, width, depth);
        }
        return {std::move(result.values)};
    }

    void addPair(Members& result, std::string_view text, std::size_t width, std::size_t depth) {
        const auto field = yamlField(text, work_, true);
        const auto rawKey = trim(field);
        if (rawKey.empty()) fail();
        if (yamlSpecial(rawKey.front()) || rawKey == "<<") fail("error.data.yaml_anchor");
        std::string key;
        if (rawKey.front() == '"' || rawKey.front() == '\'') {
            Cursor cursor{rawKey, work_};
            key = quoted(cursor, rawKey.front(), Format::Yaml);
            if (!cursor.rest.empty()) fail();
        } else {
            if (rawKey.starts_with('?') || rawKey.find_first_of("[]{}") != rawKey.npos) fail();
            key = rawKey;
        }
        const auto rest = trim(text.substr(field.size() + 1));
        result.add(std::move(key), rest.empty() ? child(width, depth + 1, true) : inlineValue(rest, width, depth + 1));
    }

    void addItem(Value::Array& values, std::string_view text, std::size_t width, std::size_t depth) {
        const auto rest = trim(text.substr(1));
        if (rest.empty()) {
            values.push_back(child(width, depth + 1));
            return;
        }
        const auto offset = static_cast<std::size_t>(rest.data() - text.data());
        if (yamlDash(rest)) values.push_back(sequence(width + offset, depth + 1, rest));
        else if (rest.front() != '[' && rest.front() != '{' && pair(rest)) {
            values.push_back(mapping(width + offset, depth + 1, rest));
        } else {
            values.push_back(inlineValue(rest, width, depth + 1));
        }
    }

    Value sequence(std::size_t width, std::size_t depth, std::string_view first) {
        depthLimit(depth);
        work_.count();
        Value::Array result;
        if (!first.empty()) addItem(result, first, width, depth);
        while (at_ < lines_.size()) {
            skip();
            if (at_ == lines_.size() || indent() != width || !yamlDash(line())) break;
            const auto text = line();
            ++at_;
            addItem(result, text, width, depth);
        }
        return {std::move(result)};
    }

    std::string block(std::string_view spec, std::size_t parent) {
        const bool fold = spec.front() == '>';
        char chomp = '\0';
        std::size_t extra = 0;
        for (const auto c : spec.substr(1)) {
            if ((c == '+' || c == '-') && chomp == '\0') chomp = c;
            else if (digit(c) && c != '0' && extra == 0) extra = static_cast<std::size_t>(c - '0');
            else fail();
        }
        std::size_t width = parent + extra;
        if (!extra) {
            auto next = at_;
            while (next < lines_.size() && lines_[next].raw.size() == lines_[next].indent) ++next;
            if (next < lines_.size() && lines_[next].indent > parent) width = lines_[next].indent;
            else width = parent + 1;
        }
        Sink out;
        bool previousPlain = false;
        bool pendingBreak = false;
        std::size_t blankLines = 0;
        while (at_ != lines_.size()) {
            work_.check();
            const auto& current = lines_[at_];
            const bool spacesOnly = current.raw.size() == current.indent;
            if (!spacesOnly && current.indent < width) break;
            const auto content = current.raw.substr(std::min(width, current.raw.size()));
            const bool plain = !content.empty() && !horizontal(content.front());
            if (fold && content.empty() && current.terminated) {
                ++blankLines;
            } else {
                if (pendingBreak) {
                    if (fold && previousPlain && plain) {
                        if (!blankLines) out.put(' ');
                    } else {
                        out.put('\n');
                    }
                }
                for (; blankLines; --blankLines) out.put('\n');
                out.add(content);
                previousPlain = plain;
                pendingBreak = current.terminated;
            }
            ++at_;
        }
        if (pendingBreak) out.put('\n');
        for (; blankLines; --blankLines) out.put('\n');
        if (chomp != '+') {
            const auto last = out.text.find_last_not_of('\n');
            if (last == out.text.npos) out.text.clear();
            else if (last + 1 < out.text.size()) out.text.resize(last + (chomp == '-' ? 1 : 2));
        }
        return std::move(out.text);
    }
};

}

Value readYaml(std::string_view input, Work& work) {
    Cursor validation{input, work};
    while (!validation.rest.empty()) {
        const auto c = validation.take();
        if ((static_cast<unsigned char>(c) < 0x20 && !space(c)) || c == '\x7f') fail();
    }
    return YamlReader(work).read(input);
}

}
