#include "xml.h"

#include "detail.h"

#include <algorithm>
#include <set>

namespace mt::formats {

namespace {

constexpr std::size_t flushSize = 1u << 16;
constexpr std::string_view replacementCharacter = "\xEF\xBF\xBD";

bool isValidName(std::string_view name) {
    if (name.empty() || detail::isDigit(name[0]) || name[0] == '-' || name[0] == '.') return false;
    return std::all_of(name.begin(), name.end(), [](char letter) {
        return static_cast<unsigned char>(letter) >= 0x80 || detail::isAlnum(letter) || letter == '_' || letter == ':' || letter == '-' || letter == '.';
    });
}

enum class Escape { Text, Attribute, None };

std::uint64_t escapeInto(std::string& output, std::string_view text, Escape mode) {
    std::uint64_t replaced = 0;
    std::size_t start = 0;
    const auto put = [&](std::size_t position, std::size_t length, std::string_view replacement) {
        output += text.substr(start, position - start);
        output += replacement;
        start = position + length;
    };
    for (std::size_t position = 0; position < text.size();) {
        const char letter = text[position];
        if (static_cast<unsigned char>(letter) >= 0x80) {
            const auto symbol = detail::readUtf8(text, position);
            if (!symbol.valid || symbol.code == 0xFFFE || symbol.code == 0xFFFF) {
                put(position, symbol.length, replacementCharacter);
                ++replaced;
            }
            position += symbol.length;
            continue;
        }
        if (mode != Escape::None) {
            if (letter == '&') put(position, 1, "&amp;");
            else if (letter == '<') put(position, 1, "&lt;");
            else if (letter == '>') put(position, 1, "&gt;");
            else if (letter == '\r') put(position, 1, "&#13;");
            else if (mode == Escape::Attribute && letter == '"') put(position, 1, "&quot;");
            else if (mode == Escape::Attribute && letter == '\n') put(position, 1, "&#10;");
            else if (mode == Escape::Attribute && letter == '\t') put(position, 1, "&#9;");
        }
        if (static_cast<unsigned char>(letter) < 0x20 && letter != '\t' && letter != '\n' && letter != '\r') {
            put(position, 1, replacementCharacter);
            ++replaced;
        }
        ++position;
    }
    output += text.substr(start);
    return replaced;
}

}

struct XmlWriter::State {
    struct Element {
        std::string name;
        bool children = false;
        bool text = false;
    };

    State(ByteSink& sink, XmlWriteOptions settings) : output(sink), options(settings) {}

    ByteSink& output;
    XmlWriteOptions options;
    std::string buffer;
    std::vector<Element> open;
    std::set<std::string, std::less<>> attributeNames;
    std::optional<Error> failure;
    std::uint64_t replaced = 0;
    bool started = false;
    bool rootDone = false;
    bool tagOpen = false;
    bool finished = false;

    void begin() {
        if (finished) detail::fail("xml.finished");
        if (started) return;
        started = true;
        if (!options.declaration) return;
        buffer += "<?xml version=\"1.0\" encoding=\"UTF-8\"";
        if (options.standalone) buffer += " standalone=\"yes\"";
        buffer += "?>\n";
    }

    void closeTag() {
        if (tagOpen) buffer += '>';
        tagOpen = false;
    }

    void newLine(std::size_t depth) {
        if (options.indent) buffer.append(1, '\n').append(depth * options.indent, ' ');
    }

    void flush(bool force) {
        if (buffer.empty() || (!force && buffer.size() < flushSize)) return;
        detail::need(output.write(asBytes(buffer)));
        buffer.clear();
    }

    void beforeChild(bool isText) {
        begin();
        closeTag();
        if (open.empty()) return;
        if (!isText && !open.back().text) newLine(open.size());
        (isText ? open.back().text : open.back().children) = true;
    }

    void start(std::string_view name) {
        if (!isValidName(name)) detail::fail("xml.name", std::string(name));
        if (open.empty() && rootDone) detail::fail("xml.name", "second root");
        beforeChild(false);
        buffer.append("<").append(name);
        open.push_back({std::string(name)});
        attributeNames.clear();
        tagOpen = true;
        flush(false);
    }

    void attribute(std::string_view name, std::string_view value) {
        if (!tagOpen) detail::fail("xml.name", "attribute without tag");
        if (!isValidName(name)) detail::fail("xml.name", std::string(name));
        if (!attributeNames.emplace(name).second) detail::fail("xml.duplicate_attribute", std::string(name));
        buffer.append(" ").append(name).append("=\"");
        replaced += escapeInto(buffer, value, Escape::Attribute);
        buffer += '"';
    }

    void needParent() const {
        if (open.empty()) detail::fail("xml.name", "text outside root");
    }

    void text(std::string_view value) {
        needParent();
        if (value.empty()) return;
        beforeChild(true);
        replaced += escapeInto(buffer, value, Escape::Text);
        flush(false);
    }

    void cdata(std::string_view value) {
        needParent();
        beforeChild(true);
        std::string safe;
        replaced += escapeInto(safe, value, Escape::None);
        buffer += "<![CDATA[";
        std::size_t position = 0;
        for (std::size_t mark = safe.find("]]>"); mark != safe.npos; mark = safe.find("]]>", position)) {
            buffer.append(safe, position, mark + 2 - position).append("]]><![CDATA[");
            position = mark + 2;
        }
        buffer.append(safe, position).append("]]>");
        flush(false);
    }

    void comment(std::string_view value) {
        beforeChild(false);
        std::string escaped;
        replaced += escapeInto(escaped, value, Escape::None);
        std::string safe;
        for (const char letter : escaped) {
            if (letter == '-' && safe.ends_with('-')) safe += ' ';
            safe += letter;
        }
        if (safe.ends_with('-')) safe += ' ';
        buffer.append("<!--").append(safe).append("-->");
        flush(false);
    }

    void instruction(std::string_view target, std::string_view value) {
        if (!isValidName(target) || value.find("?>") != value.npos) detail::fail("xml.name", std::string(target));
        beforeChild(false);
        buffer.append("<?").append(target);
        if (!value.empty()) {
            buffer += ' ';
            replaced += escapeInto(buffer, value, Escape::None);
        }
        buffer += "?>";
    }

    void end() {
        if (open.empty()) detail::fail("xml.name", "end without start");
        const Element element = std::move(open.back());
        open.pop_back();
        if (tagOpen) {
            buffer += "/>";
            tagOpen = false;
        } else {
            if (element.children && !element.text) newLine(open.size());
            buffer.append("</").append(element.name).append(">");
        }
        if (open.empty()) rootDone = true;
        flush(false);
    }

    void finish() {
        if (finished) detail::fail("xml.finished");
        if (!open.empty() || !rootDone) detail::fail("xml.name", open.empty() ? "no root" : "unclosed " + open.back().name);
        if (options.indent) buffer += '\n';
        flush(true);
        finished = true;
    }

    template<class Function>
    void run(Function&& function) {
        if (failure) return;
        if (const Status status = detail::guarded(std::forward<Function>(function)); !status) failure = status.error();
    }
};

XmlWriter::XmlWriter(ByteSink& output, XmlWriteOptions options) : state_(std::make_unique<State>(output, options)) {}
XmlWriter::~XmlWriter() = default;

XmlWriter& XmlWriter::start(std::string_view name) {
    state_->run([&] { state_->start(name); });
    return *this;
}

XmlWriter& XmlWriter::attribute(std::string_view name, std::string_view value) {
    state_->run([&] { state_->attribute(name, value); });
    return *this;
}

XmlWriter& XmlWriter::text(std::string_view value) {
    state_->run([&] { state_->text(value); });
    return *this;
}

XmlWriter& XmlWriter::cdata(std::string_view value) {
    state_->run([&] { state_->cdata(value); });
    return *this;
}

XmlWriter& XmlWriter::comment(std::string_view value) {
    state_->run([&] { state_->comment(value); });
    return *this;
}

XmlWriter& XmlWriter::processingInstruction(std::string_view target, std::string_view value) {
    state_->run([&] { state_->instruction(target, value); });
    return *this;
}

XmlWriter& XmlWriter::end() {
    state_->run([&] { state_->end(); });
    return *this;
}

XmlWriter& XmlWriter::element(std::string_view name, std::string_view text) {
    return start(name).text(text).end();
}

Status XmlWriter::finish() {
    state_->run([&] { state_->finish(); });
    if (state_->failure) return *state_->failure;
    return {};
}

std::uint64_t XmlWriter::replacedCharacters() const {
    return state_->replaced;
}

void writeXml(XmlWriter& writer, const XmlNode& node) {
    if (node.kind == XmlNode::Kind::Text) {
        writer.text(node.text);
        return;
    }
    if (node.kind == XmlNode::Kind::Comment) {
        writer.comment(node.text);
        return;
    }
    writer.start(node.name);
    for (const auto& attribute : node.attributes) writer.attribute(attribute.name, attribute.value);
    for (const XmlNode& child : node.children) writeXml(writer, child);
    writer.end();
}

std::string escapeXml(std::string_view text) {
    std::string result;
    escapeInto(result, text, Escape::Attribute);
    return result;
}

}
