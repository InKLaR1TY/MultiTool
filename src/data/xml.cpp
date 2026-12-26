#include "detail.h"

namespace mt::data::detail {

namespace {

bool xmlChar(unsigned c) {
    return c == 9 || c == 10 || c == 13 || (c >= 0x20 && c <= 0xd7ff) ||
           (c >= 0xe000 && c <= 0xfffd) || (c >= 0x10000 && c <= 0x10ffff);
}

unsigned codepoint(Cursor& cursor) {
    const auto lead = static_cast<unsigned char>(cursor.take());
    if (lead < 0x80) return lead;
    const int count = lead < 0xe0 ? 1 : (lead < 0xf0 ? 2 : 3);
    auto code = static_cast<unsigned>(lead) & (0x7fu >> (count + 1));
    for (int i = 0; i < count; ++i) code = (code << 6) | (static_cast<unsigned char>(cursor.take()) & 0x3f);
    return code;
}

bool nameStart(unsigned c) {
    return (c < 128 && alpha(static_cast<char>(c))) || c == ':' || c == '_' ||
           (c >= 0xc0 && c <= 0xd6) || (c >= 0xd8 && c <= 0xf6) || (c >= 0xf8 && c <= 0x2ff) ||
           (c >= 0x370 && c <= 0x37d) || (c >= 0x37f && c <= 0x1fff) ||
           (c >= 0x200c && c <= 0x200d) || (c >= 0x2070 && c <= 0x218f) ||
           (c >= 0x2c00 && c <= 0x2fef) || (c >= 0x3001 && c <= 0xd7ff) ||
           (c >= 0xf900 && c <= 0xfdcf) || (c >= 0xfdf0 && c <= 0xfffd) ||
           (c >= 0x10000 && c <= 0xeffff);
}

bool namePart(unsigned c) {
    return nameStart(c) || (c >= '0' && c <= '9') || c == '.' || c == '-' || c == 0xb7 ||
           (c >= 0x300 && c <= 0x36f) || (c >= 0x203f && c <= 0x2040);
}

std::string_view name(Cursor& cursor) {
    const auto original = cursor.rest;
    if (!nameStart(codepoint(cursor))) fail();
    while (!cursor.rest.empty()) {
        auto next = cursor;
        if (!namePart(codepoint(next))) break;
        cursor.rest = next.rest;
    }
    return original.substr(0, original.size() - cursor.rest.size());
}

void entity(Cursor& cursor, std::string& text) {
    if (cursor.eat("amp;")) text.push_back('&');
    else if (cursor.eat("lt;")) text.push_back('<');
    else if (cursor.eat("gt;")) text.push_back('>');
    else if (cursor.eat("quot;")) text.push_back('"');
    else if (cursor.eat("apos;")) text.push_back('\'');
    else if (cursor.eat("#")) {
        const unsigned radix = cursor.eat("x") ? 16u : 10u;
        unsigned value = 0;
        bool any = false;
        while (!cursor.eat(";")) {
            const auto c = cursor.take();
            unsigned digitValue = radix;
            if (digit(c)) digitValue = static_cast<unsigned>(c - '0');
            else if (c >= 'a' && c <= 'f') digitValue = static_cast<unsigned>(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') digitValue = static_cast<unsigned>(c - 'A' + 10);
            if (digitValue >= radix || value > (0x10ffffu - digitValue) / radix) fail("error.data.xml_entity");
            value = value * radix + digitValue;
            any = true;
        }
        if (!any || !xmlChar(value)) fail("error.data.xml_entity");
        utf8(text, value);
    } else fail("error.data.xml_entity");
}

void xmlText(Cursor& cursor, std::string& out, bool attribute, char delimiter) {
    while (!cursor.rest.empty() && cursor.peek() != delimiter) {
        if (cursor.eat("&")) {
            entity(cursor, out);
        } else if (cursor.eat("\r\n") || cursor.eat("\r")) {
            out.push_back(attribute ? ' ' : '\n');
        } else {
            if (cursor.peek() == '<' || (!attribute && cursor.rest.starts_with("]]>"))) fail();
            const auto original = cursor.rest;
            const auto code = codepoint(cursor);
            if (attribute && (code == '\n' || code == '\t')) out.push_back(' ');
            else out.append(original.substr(0, original.size() - cursor.rest.size()));
        }
    }
}

bool misc(Cursor& cursor) {
    if (cursor.eat("<!--")) {
        const auto end = cursor.rest.find("--");
        if (end == cursor.rest.npos || !cursor.rest.substr(end).starts_with("-->")) fail();
        cursor.rest.remove_prefix(end + 3);
        cursor.work.notice("notice.data.metadata_loss");
        return true;
    }
    if (cursor.rest.starts_with("<!DOCTYPE") || cursor.rest.starts_with("<!ENTITY")) fail("error.data.xml_entity");
    if (cursor.eat("<?")) {
        const auto target = name(cursor);
        if (target.size() == 3 && (target[0] == 'x' || target[0] == 'X') &&
            (target[1] == 'm' || target[1] == 'M') && (target[2] == 'l' || target[2] == 'L')) fail();
        if (!space(cursor.peek()) && !cursor.rest.starts_with("?>")) fail();
        const auto end = cursor.rest.find("?>");
        if (end == cursor.rest.npos) fail();
        cursor.rest.remove_prefix(end + 2);
        cursor.work.notice("notice.data.metadata_loss");
        return true;
    }
    return false;
}

void skipMisc(Cursor& cursor) {
    do {
        cursor.work.check();
        cursor.ws();
    } while (misc(cursor));
}

struct Element {
    std::string_view tag;
    Value::Object attributes;
    bool empty;
};

Element start(Cursor& cursor, bool typed = false) {
    if (cursor.rest.starts_with("<!DOCTYPE") || cursor.rest.starts_with("<!ENTITY")) fail("error.data.xml_entity");
    cursor.expect("<");
    const auto tag = name(cursor);
    Members attributes;
    while (true) {
        const bool spaced = space(cursor.peek());
        cursor.ws();
        if (cursor.eat("/>")) return {tag, std::move(attributes.values), true};
        if (cursor.eat(">")) return {tag, std::move(attributes.values), false};
        if (!spaced) fail();
        if (!typed) cursor.work.count();
        else if (attributes.values.size() >= 2) fail();
        const auto key = name(cursor);
        cursor.ws();
        cursor.expect("=");
        cursor.ws();
        const auto delimiter = cursor.take();
        if (delimiter != '\'' && delimiter != '"') fail();
        std::string text;
        xmlText(cursor, text, true, delimiter);
        cursor.expect(std::string_view(&delimiter, 1));
        attributes.add(std::string(key), {std::move(text)});
    }
}

void close(Cursor& cursor, std::string_view tag) {
    cursor.expect("</");
    if (name(cursor) != tag) fail();
    cursor.ws();
    cursor.expect(">");
}

void cdata(Cursor& cursor, std::string& out) {
    const auto end = cursor.rest.find("]]>");
    if (end == cursor.rest.npos) fail();
    Cursor content{cursor.rest.substr(0, end), cursor.work};
    while (!content.rest.empty()) {
        if (content.eat("\r\n") || content.eat("\r")) out.push_back('\n');
        else out.push_back(content.take());
    }
    cursor.rest.remove_prefix(end + 3);
}

Value nativeElement(Cursor& cursor, std::size_t depth) {
    depthLimit(depth + 2);
    cursor.work.count(4);
    auto element = start(cursor);
    Value::Array children;
    std::string text;
    const auto flush = [&] {
        if (text.empty()) return;
        cursor.work.count();
        children.push_back({std::exchange(text, {})});
    };
    if (!element.empty) {
        while (!cursor.rest.starts_with("</")) {
            cursor.work.check();
            if (cursor.rest.empty()) fail();
            if (cursor.eat("<![CDATA[")) cdata(cursor, text);
            else if (misc(cursor)) continue;
            else if (cursor.peek() == '<') {
                flush();
                children.push_back(nativeElement(cursor, depth + 2));
            } else xmlText(cursor, text, false, '<');
        }
        flush();
        close(cursor, element.tag);
    }
    return {Value::Object{
        {"$name", {std::string(element.tag)}},
        {"$attributes", {std::move(element.attributes)}},
        {"$children", {std::move(children)}}
    }};
}

std::string_view attribute(const Element& element, std::string_view key) {
    const auto it = std::find_if(element.attributes.begin(), element.attributes.end(),
                                [key](const auto& pair) { return pair.first == key; });
    if (it == element.attributes.end()) fail();
    return std::get<std::string>(it->second.data);
}

Value typedValue(Cursor& cursor, std::size_t depth, std::string* key) {
    depthLimit(depth);
    cursor.work.count();
    const auto element = start(cursor, true);
    if (element.attributes.size() != (key ? 2u : 1u) || element.tag != "value") fail();
    if (key) *key = attribute(element, "key");
    const auto type = attribute(element, "type");
    if (type == "object" || type == "array") {
        Members object;
        Value::Array array;
        if (!element.empty) {
            skipMisc(cursor);
            while (!cursor.rest.starts_with("</")) {
                if (type == "object") {
                    std::string childKey;
                    auto child = typedValue(cursor, depth + 1, &childKey);
                    object.add(std::move(childKey), std::move(child));
                } else array.push_back(typedValue(cursor, depth + 1, nullptr));
                skipMisc(cursor);
            }
            close(cursor, element.tag);
        }
        if (type == "object") return {std::move(object.values)};
        return {std::move(array)};
    }
    std::string text;
    if (!element.empty) {
        xmlText(cursor, text, false, '<');
        close(cursor, element.tag);
    }
    if (type == "string") return {std::move(text)};
    if (type == "null" && text.empty()) return {};
    if (type == "boolean" && (text == "true" || text == "false")) return {text == "true"};
    if (type == "datetime" && dateTime(text)) return {DateTime{std::move(text)}};
    if (type == "decimal" && decimal(text)) return {Number{std::move(text), Number::Syntax::Decimal}};
    if (type == "toml-number" && tomlNumber(text)) return {Number{std::move(text), Number::Syntax::Toml}};
    if (type == "yaml-number" && yamlNumber(text)) return {Number{std::move(text), Number::Syntax::Yaml}};
    fail();
}

void xmlEscape(Sink& out, std::string_view text, Work& work, bool attributeValue = false) {
    Cursor cursor{text, work};
    while (!cursor.rest.empty()) {
        const auto original = cursor.rest;
        const auto code = codepoint(cursor);
        if (!xmlChar(code)) fail("error.data.representation");
        if (code == '&') out.add("&amp;");
        else if (code == '<') out.add("&lt;");
        else if (code == '>') out.add("&gt;");
        else if (code == '\r') out.add("&#13;");
        else if (attributeValue && code == '"') out.add("&quot;");
        else if (attributeValue && code == '\n') out.add("&#10;");
        else if (attributeValue && code == '\t') out.add("&#9;");
        else out.add(original.substr(0, original.size() - cursor.rest.size()));
    }
}

struct NativeFields {
    const std::string* name = nullptr;
    const Value::Object* attributes = nullptr;
    const Value::Array* children = nullptr;

    explicit operator bool() const { return name && attributes && children; }
};

NativeFields nativeFields(const Value& value) {
    const auto* object = std::get_if<Value::Object>(&value.data);
    if (!object || object->size() != 3) return {};
    NativeFields fields;
    for (const auto& [key, item] : *object) {
        if (key == "$name") fields.name = std::get_if<std::string>(&item.data);
        else if (key == "$attributes") fields.attributes = std::get_if<Value::Object>(&item.data);
        else if (key == "$children") fields.children = std::get_if<Value::Array>(&item.data);
    }
    return fields;
}

void xmlName(Sink& out, std::string_view text, Work& work) {
    Cursor cursor{text, work};
    if (text.empty() || !nameStart(codepoint(cursor))) fail("error.data.representation");
    while (!cursor.rest.empty()) if (!namePart(codepoint(cursor))) fail("error.data.representation");
    out.add(text);
}

void writeNative(NativeFields fields, Sink& out, Work& work) {
    work.check();
    out.put('<');
    xmlName(out, *fields.name, work);
    for (const auto& [key, value] : *fields.attributes) {
        const auto* text = std::get_if<std::string>(&value.data);
        if (!text) fail("error.data.representation");
        out.put(' ');
        xmlName(out, key, work);
        out.add("=\"");
        xmlEscape(out, *text, work, true);
        out.put('"');
    }
    if (fields.children->empty()) {
        out.add("/>");
        return;
    }
    out.put('>');
    for (const auto& child : *fields.children) {
        if (const auto* text = std::get_if<std::string>(&child.data)) {
            xmlEscape(out, *text, work);
        } else {
            const auto nested = nativeFields(child);
            if (!nested) fail("error.data.representation");
            writeNative(nested, out, work);
        }
    }
    out.add("</");
    out.add(*fields.name);
    out.put('>');
}

std::string_view typeName(const Value& value) {
    return std::visit([](const auto& item) -> std::string_view {
        using T = std::decay_t<decltype(item)>;
        if constexpr (std::is_same_v<T, Value::Object>) return "object";
        else if constexpr (std::is_same_v<T, Value::Array>) return "array";
        else if constexpr (std::is_same_v<T, bool>) return "boolean";
        else if constexpr (std::is_same_v<T, std::nullptr_t>) return "null";
        else if constexpr (std::is_same_v<T, std::string>) return "string";
        else if constexpr (std::is_same_v<T, DateTime>) return "datetime";
        else {
            if (item.syntax == Number::Syntax::Yaml) return "yaml-number";
            if (item.syntax == Number::Syntax::Toml) return "toml-number";
            return "decimal";
        }
    }, value.data);
}

void writeTyped(const Value& value, Sink& out, Work& work, const std::string* key = nullptr) {
    work.check();
    out.add("<value type=\"");
    out.add(typeName(value));
    out.put('"');
    if (key) {
        out.add(" key=\"");
        xmlEscape(out, *key, work, true);
        out.put('"');
    }
    out.put('>');
    std::visit([&](const auto& item) {
        using T = std::decay_t<decltype(item)>;
        if constexpr (std::is_same_v<T, Value::Object>) {
            for (const auto& [name, child] : item) writeTyped(child, out, work, &name);
        } else if constexpr (std::is_same_v<T, Value::Array>) {
            for (const auto& child : item) writeTyped(child, out, work);
        } else if constexpr (std::is_same_v<T, bool>) out.add(item ? "true" : "false");
        else if constexpr (std::is_same_v<T, std::string>) xmlEscape(out, item, work);
        else if constexpr (!std::is_same_v<T, std::nullptr_t>) out.add(item.text);
    }, value.data);
    out.add("</value>");
}

std::string_view declarationValue(Cursor& cursor) {
    cursor.ws();
    cursor.expect("=");
    cursor.ws();
    const auto quoteChar = cursor.take();
    if (quoteChar != '"' && quoteChar != '\'') fail();
    const auto end = cursor.rest.find(quoteChar);
    if (end == cursor.rest.npos) fail();
    const auto value = cursor.rest.substr(0, end);
    cursor.rest.remove_prefix(end + 1);
    return value;
}

void declaration(Cursor& cursor) {
    if (!cursor.rest.starts_with("<?xml") || cursor.rest.size() <= 5 || !space(cursor.rest[5])) return;
    cursor.expect("<?xml");
    cursor.ws();
    cursor.expect("version");
    if (declarationValue(cursor) != "1.0") fail("error.data.xml_version");
    bool separator = space(cursor.peek());
    cursor.ws();
    if (separator && cursor.eat("encoding")) {
        const auto encoding = declarationValue(cursor);
        if (encoding.empty() || !alpha(encoding.front()) ||
            !std::ranges::all_of(encoding.substr(1), [](char c) {
                return alpha(c) || digit(c) || c == '.' || c == '_' || c == '-';
            })) fail();
        separator = space(cursor.peek());
        cursor.ws();
    }
    if (separator && cursor.eat("standalone")) {
        const auto standalone = declarationValue(cursor);
        if (standalone != "yes" && standalone != "no") fail();
    }
    cursor.ws();
    cursor.expect("?>");
    cursor.work.notice("notice.data.metadata_loss");
}

}

Value readXml(std::string_view input, Work& work) {
    Cursor validation{input, work};
    while (!validation.rest.empty()) {
        if (!xmlChar(codepoint(validation))) fail("error.data.xml_character");
    }
    Cursor cursor{input, work};
    declaration(cursor);
    cursor.ws();
    const auto typed = cursor.eat("<?mt-data version=\"1\"?>");
    skipMisc(cursor);
    auto value = typed ? typedValue(cursor, 1, nullptr) : nativeElement(cursor, 1);
    skipMisc(cursor);
    if (!cursor.rest.empty()) fail();
    return value;
}

void writeXml(const Value& value, Sink& out, Work& work) {
    const auto fields = nativeFields(value);
    if (fields) writeNative(fields, out, work);
    else {
        out.add("<?mt-data version=\"1\"?>\n");
        writeTyped(value, out, work);
    }
    out.put('\n');
}

}
