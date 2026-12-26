#include "detail.h"

namespace mt::data::detail {

namespace {

void horizontalSpace(Cursor& cursor) {
    while (horizontal(cursor.peek())) cursor.take();
}

bool newline(Cursor& cursor) {
    return cursor.eat("\r\n") || cursor.eat("\n");
}

void tomlComment(Cursor& cursor) {
    if (!cursor.eat("#")) return;
    cursor.work.notice("notice.data.metadata_loss");
    while (!cursor.rest.empty() && cursor.peek() != '\r' && cursor.peek() != '\n') {
        const auto c = static_cast<unsigned char>(cursor.take());
        if ((c < 0x20 && c != '\t') || c == 0x7f) fail();
    }
}

void tomlSpace(Cursor& cursor) {
    do {
        horizontalSpace(cursor);
        tomlComment(cursor);
    } while (newline(cursor));
}

bool bareKey(char c) { return alpha(c) || digit(c) || c == '_' || c == '-'; }

std::vector<std::string> tomlPath(Cursor& cursor) {
    std::vector<std::string> path;
    do {
        horizontalSpace(cursor);
        if (cursor.peek() == '"' || cursor.peek() == '\'') {
            path.push_back(quoted(cursor, cursor.peek(), Format::Toml));
        } else {
            const auto original = cursor.rest;
            while (bareKey(cursor.peek())) cursor.take();
            if (original.size() == cursor.rest.size()) fail();
            path.emplace_back(original.substr(0, original.size() - cursor.rest.size()));
        }
        depthLimit(path.size());
        horizontalSpace(cursor);
    } while (cursor.eat("."));
    return path;
}

std::string tomlString(Cursor& cursor) {
    const auto delimiter = cursor.peek();
    const auto triple = delimiter == '"' ? "\"\"\""sv : "'''"sv;
    if (!cursor.eat(triple)) return quoted(cursor, delimiter, Format::Toml);
    newline(cursor);
    std::string out;
    while (!cursor.rest.empty()) {
        if (cursor.eat(triple)) {
            for (int i = 0; i < 2 && cursor.peek() == delimiter; ++i) out.push_back(cursor.take());
            return out;
        }
        if (newline(cursor)) {
            out.push_back('\n');
            continue;
        }
        const auto c = cursor.take();
        if (c == '\\' && delimiter == '"') {
            if (horizontal(cursor.peek()) || cursor.peek() == '\r' || cursor.peek() == '\n') {
                horizontalSpace(cursor);
                if (!newline(cursor)) fail();
                while (space(cursor.peek())) {
                    if (!newline(cursor) && !horizontal(cursor.take())) fail();
                }
            } else {
                appendEscape(cursor, out, Format::Toml);
            }
        } else {
            if ((static_cast<unsigned char>(c) < 0x20 && c != '\t') || c == '\x7f') fail();
            out.push_back(c);
        }
    }
    fail();
}

enum class NodeKind { Implicit, Section, Dotted, Scalar, ArrayTables };

struct TomlNode {
    NodeKind kind;
    std::size_t depth;
    Value value;
    std::map<std::string, std::size_t, std::less<>> indices;
    std::vector<std::pair<std::string, TomlNode>> fields;
    std::vector<TomlNode> tables;

    TomlNode(NodeKind nodeKind, std::size_t nodeDepth) : kind(nodeKind), depth(nodeDepth) {}

    TomlNode* find(std::string_view key) {
        const auto it = indices.find(key);
        return it == indices.end() ? nullptr : &fields[it->second].second;
    }

    TomlNode& add(std::string key, NodeKind nodeKind, Work& work) {
        depthLimit(depth + 1);
        work.count();
        if (!indices.emplace(key, fields.size()).second) fail("error.data.duplicate_key");
        return fields.emplace_back(std::move(key), TomlNode(nodeKind, depth + 1)).second;
    }

    Value release(Work& work) {
        work.check();
        if (kind == NodeKind::Scalar) return std::move(value);
        if (kind == NodeKind::ArrayTables) {
            Value::Array array;
            array.reserve(tables.size());
            for (auto& table : tables) array.push_back(table.release(work));
            return {std::move(array)};
        }
        Value::Object object;
        object.reserve(fields.size());
        for (auto& [key, node] : fields) {
            object.emplace_back(std::move(key), node.release(work));
        }
        return {std::move(object)};
    }
};

Value tomlValue(Cursor& cursor, std::size_t depth);

void assignment(Cursor& cursor, TomlNode& table) {
    auto path = tomlPath(cursor);
    cursor.expect("=");
    auto* current = &table;
    for (std::size_t i = 0; i + 1 < path.size(); ++i) {
        auto* child = current->find(path[i]);
        if (!child) child = &current->add(std::move(path[i]), NodeKind::Dotted, cursor.work);
        if (child->kind != NodeKind::Dotted) fail("error.data.duplicate_key");
        current = child;
    }
    auto& child = current->add(std::move(path.back()), NodeKind::Scalar, cursor.work);
    child.value = tomlValue(cursor, child.depth);
}

Value tomlArray(Cursor& cursor, std::size_t depth) {
    Value::Array values;
    tomlSpace(cursor);
    while (!cursor.eat("]")) {
        values.push_back(tomlValue(cursor, depth + 1));
        tomlSpace(cursor);
        if (!cursor.eat(",")) {
            cursor.expect("]");
            break;
        }
        tomlSpace(cursor);
    }
    return {std::move(values)};
}

Value tomlInline(Cursor& cursor, std::size_t depth) {
    TomlNode table(NodeKind::Section, depth);
    horizontalSpace(cursor);
    if (cursor.eat("}")) return {Value::Object{}};
    do {
        assignment(cursor, table);
        horizontalSpace(cursor);
    } while (cursor.eat(","));
    cursor.expect("}");
    return table.release(cursor.work);
}

Value tomlValue(Cursor& cursor, std::size_t depth) {
    depthLimit(depth);
    cursor.work.count();
    horizontalSpace(cursor);
    if (cursor.peek() == '"' || cursor.peek() == '\'') return {tomlString(cursor)};
    if (cursor.eat("[")) return tomlArray(cursor, depth);
    if (cursor.eat("{")) return tomlInline(cursor, depth);
    const auto original = cursor.rest;
    while (!cursor.rest.empty() && " \t\r\n,]}#"sv.find(cursor.peek()) == std::string_view::npos) cursor.take();
    auto text = original.substr(0, original.size() - cursor.rest.size());
    if (text.size() == 10 && dateTime(text) && cursor.rest.size() > 1 && cursor.peek() == ' ' && digit(cursor.rest[1])) {
        cursor.take();
        while (!cursor.rest.empty() && " \t\r\n,]}#"sv.find(cursor.peek()) == std::string_view::npos) cursor.take();
        text = original.substr(0, original.size() - cursor.rest.size());
    }
    if (text == "true") return {true};
    if (text == "false") return {false};
    if (dateTime(text)) return {DateTime{std::string(text)}};
    if (!tomlNumber(text)) fail();
    return {Number{std::string(text), decimal(text) ? Number::Syntax::Decimal : Number::Syntax::Toml}};
}

TomlNode& section(Cursor& cursor, TomlNode& root) {
    const bool array = cursor.eat("[");
    auto path = tomlPath(cursor);
    cursor.expect(array ? "]]" : "]");
    auto* current = &root;
    for (std::size_t i = 0; i + 1 < path.size(); ++i) {
        auto* child = current->find(path[i]);
        if (!child) child = &current->add(std::move(path[i]), NodeKind::Implicit, cursor.work);
        if (child->kind == NodeKind::Scalar) fail("error.data.duplicate_key");
        current = child->kind == NodeKind::ArrayTables ? &child->tables.back() : child;
    }
    auto* child = current->find(path.back());
    if (!child) child = &current->add(std::move(path.back()), array ? NodeKind::ArrayTables : NodeKind::Implicit, cursor.work);
    if (array && child->kind == NodeKind::ArrayTables) {
        depthLimit(child->depth + 1);
        cursor.work.count();
        return child->tables.emplace_back(NodeKind::Section, child->depth + 1);
    }
    if (array || child->kind != NodeKind::Implicit) fail("error.data.duplicate_key");
    child->kind = NodeKind::Section;
    return *child;
}

void tomlWriteValue(const Value& value, Sink& out, Work& work);

void tomlPair(std::string_view key, const Value& value, Sink& out, Work& work) {
    quote(out, key, Format::Toml, work);
    out.add(" = ");
    tomlWriteValue(value, out, work);
}

void tomlWriteValue(const Value& value, Sink& out, Work& work) {
    work.check();
    std::visit([&](const auto& item) {
        using T = std::decay_t<decltype(item)>;
        if constexpr (std::is_same_v<T, Value::Object>) {
            out.put('{');
            bool first = true;
            for (const auto& [key, child] : item) {
                if (!std::exchange(first, false)) out.add(", ");
                tomlPair(key, child, out, work);
            }
            out.put('}');
        } else if constexpr (std::is_same_v<T, Value::Array>) {
            out.put('[');
            bool first = true;
            for (const auto& child : item) {
                if (!std::exchange(first, false)) out.add(", ");
                tomlWriteValue(child, out, work);
            }
            out.put(']');
        } else if constexpr (std::is_same_v<T, bool>) {
            out.add(item ? "true" : "false");
        } else if constexpr (std::is_same_v<T, std::nullptr_t>) {
            out.add("\"null\"");
            work.notice("notice.data.type_loss");
        } else if constexpr (std::is_same_v<T, std::string>) {
            quote(out, item, Format::Toml, work);
        } else if constexpr (std::is_same_v<T, DateTime>) {
            out.add(item.text);
        } else {
            const auto text = numberText(item, Format::Toml, work);
            if (text.empty()) quote(out, item.text, Format::Toml, work);
            else out.add(text);
        }
    }, value.data);
}

bool iniName(std::string_view text) {
    return !text.empty() && trim(text) == text && text.find_first_of("=[];\r\n#\0"sv) == text.npos;
}

void iniPair(std::string_view key, const Value& value, Sink& out, Work& work) {
    if (!iniName(key)) fail("error.data.representation");
    out.add(key);
    out.put('=');
    if (const auto* text = std::get_if<std::string>(&value.data)) {
        if (trim(*text) != *text || text->find_first_of("\r\n\0"sv) != text->npos) {
            work.notice("notice.data.ini_quoted");
            quote(out, *text, Format::Json, work);
        } else out.add(*text);
    } else if (const auto* number = std::get_if<Number>(&value.data)) {
        out.add(number->text);
        work.notice("notice.data.type_loss");
    } else if (const auto* date = std::get_if<DateTime>(&value.data)) {
        out.add(date->text);
        work.notice("notice.data.type_loss");
    } else {
        const auto converted = writeValue(Format::Json, value, work.stop);
        if (!converted) fail(converted.errorKey);
        out.add(std::string_view(converted.value).substr(0, converted.value.size() - 1));
        work.notice("notice.data.type_loss");
        if (std::holds_alternative<Value::Object>(value.data) || std::holds_alternative<Value::Array>(value.data)) {
            work.notice("notice.data.structure_loss");
        }
        for (const auto& notice : converted.notices) work.notice(notice.key);
    }
    out.put('\n');
}

}

Value readToml(std::string_view input, Work& work) {
    Cursor cursor{input, work};
    TomlNode root(NodeKind::Section, 1);
    auto* current = &root;
    tomlSpace(cursor);
    while (!cursor.rest.empty()) {
        work.check();
        if (cursor.eat("[")) current = &section(cursor, root);
        else assignment(cursor, *current);
        horizontalSpace(cursor);
        tomlComment(cursor);
        if (!cursor.rest.empty() && !newline(cursor)) fail();
        tomlSpace(cursor);
    }
    return root.release(work);
}

void writeToml(const Value& value, Sink& out, Work& work) {
    const auto* root = std::get_if<Value::Object>(&value.data);
    if (!root) {
        work.notice("notice.data.root_wrapped");
        tomlPair("value", value, out, work);
        out.put('\n');
        return;
    }
    for (const auto& [key, child] : *root) {
        tomlPair(key, child, out, work);
        out.put('\n');
    }
}

Value readIni(std::string_view input, Work& work) {
    if (input.find('\0') != input.npos) fail();
    Lines lines{input};
    Members root;
    Members section;
    std::string name;
    std::string_view line;
    while (lines.next(line)) {
        work.check();
        line = trim(line);
        if (line.empty()) continue;
        if (line.starts_with(';') || line.starts_with('#')) {
            work.notice("notice.data.metadata_loss");
            continue;
        }
        work.count();
        if (line.starts_with('[') && line.ends_with(']')) {
            if (!name.empty()) root.add(std::move(name), {std::move(section.values)});
            section = {};
            const auto title = trim(line.substr(1, line.size() - 2));
            if (!iniName(title)) fail();
            name = title;
            continue;
        }
        const auto separator = line.find('=');
        if (separator == line.npos) fail();
        const auto key = trim(line.substr(0, separator));
        if (!iniName(key)) fail();
        auto& members = name.empty() ? root : section;
        members.add(std::string(key), {std::string(trim(line.substr(separator + 1)))});
    }
    if (!name.empty()) root.add(std::move(name), {std::move(section.values)});
    return {std::move(root.values)};
}

void writeIni(const Value& value, Sink& out, Work& work) {
    const auto* root = std::get_if<Value::Object>(&value.data);
    if (!root) {
        work.notice("notice.data.root_wrapped");
        iniPair("value", value, out, work);
        return;
    }
    bool sectionSeen = false;
    for (const auto& [key, child] : *root) {
        work.check();
        if (std::holds_alternative<Value::Object>(child.data)) sectionSeen = true;
        else {
            if (sectionSeen) work.notice("notice.data.order_loss");
            iniPair(key, child, out, work);
        }
    }
    for (const auto& [key, child] : *root) {
        work.check();
        const auto* section = std::get_if<Value::Object>(&child.data);
        if (!section) continue;
        if (!iniName(key)) fail("error.data.representation");
        out.put('[');
        out.add(key);
        out.add("]\n");
        for (const auto& [name, item] : *section) iniPair(name, item, out, work);
    }
}

}
