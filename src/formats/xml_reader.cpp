#include "xml.h"

#include "detail.h"
#include "entities.h"
#include "shared/strings.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <map>

namespace mt::formats {

namespace {

constexpr std::size_t chunkSize = 1u << 16;
constexpr std::size_t probeSize = 1024;
constexpr std::size_t maxAttributes = 65536;
constexpr std::size_t maxNameLength = 4096;

class PrefixedSource final : public ByteSource {
public:
    PrefixedSource(Bytes prefix, ByteSource& rest) : prefix_(std::move(prefix)), rest_(rest) {}
    Result<std::size_t> read(std::span<std::uint8_t> buffer) override {
        if (position_ == prefix_.size()) return rest_.read(buffer);
        const std::size_t count = std::min(buffer.size(), prefix_.size() - position_);
        std::memcpy(buffer.data(), prefix_.data() + position_, count);
        position_ += count;
        return count;
    }

private:
    Bytes prefix_;
    std::size_t position_ = 0;
    ByteSource& rest_;
};

constexpr auto nameLetters = [] {
    std::array<bool, 256> table{};
    for (std::size_t letter = 0; letter < 256; ++letter) {
        table[letter] = letter >= 0x80 || (letter >= 'a' && letter <= 'z') || (letter >= 'A' && letter <= 'Z')
            || (letter >= '0' && letter <= '9') || letter == '_' || letter == ':' || letter == '-' || letter == '.';
    }
    return table;
}();

bool isNameLetter(char letter) {
    return nameLetters[static_cast<unsigned char>(letter)];
}

bool isNameStart(char letter) {
    return isNameLetter(letter) && !detail::isDigit(letter) && letter != '-' && letter != '.';
}

bool isXmlSpace(char letter) {
    return letter == ' ' || letter == '\t' || letter == '\n' || letter == '\r';
}

bool isBadControl(char letter) {
    return static_cast<unsigned char>(letter) < 0x20 && !isXmlSpace(letter);
}

bool isXmlCharacter(std::uint32_t code) {
    return code == 9 || code == 10 || code == 13 || (code >= 0x20 && code < 0xD800) || (code >= 0xE000 && code <= 0x10FFFF
        && code != 0xFFFE && code != 0xFFFF);
}

std::string declaredEncoding(std::string_view head) {
    if (!head.starts_with("<?xml")) return {};
    head = head.substr(0, head.find("?>"));
    std::size_t position = head.find("encoding");
    if (position == head.npos) return {};
    position += 8;
    while (position < head.size() && (isXmlSpace(head[position]) || head[position] == '=')) ++position;
    if (position >= head.size() || (head[position] != '"' && head[position] != '\'')) return {};
    const std::size_t end = head.find(head[position], position + 1);
    return end == head.npos ? std::string{} : std::string(head.substr(position + 1, end - position - 1));
}

}

struct XmlReader::State {
    State(ByteSource& source, XmlOptions settings) : input(source), options(std::move(settings)) {}

    struct Binding {
        std::string prefix;
        std::size_t depth;
    };

    ByteSource& input;
    XmlOptions options;
    std::optional<PrefixedSource> prefixed;
    std::optional<DecodingSource> decoded;
    std::string buffer;
    std::size_t position = 0;
    std::uint64_t finishedLines = 0;
    std::uint64_t finishedColumn = 0;
    bool ended = false;
    bool afterReturn = false;
    bool opened = false;
    bool rootSeen = false;
    bool pendingEnd = false;
    bool finished = false;

    std::vector<std::string> open;
    std::vector<Binding> bindings;
    std::map<std::string, std::vector<std::string>, std::less<>> namespaces;
    std::string elementName;
    std::string elementUri;
    std::vector<XmlAttribute> attributes;
    std::vector<XmlAttribute> spare;
    std::string text;
    std::optional<Error> failure;

    XmlPosition where() const {
        const std::string_view passed = std::string_view(buffer).substr(0, position);
        const auto lines = static_cast<std::uint64_t>(std::count(passed.begin(), passed.end(), '\n'));
        const std::size_t last = passed.rfind('\n');
        const std::string_view tail = last == passed.npos ? passed : passed.substr(last + 1);
        const auto letters = static_cast<std::uint64_t>(std::count_if(tail.begin(), tail.end(), [](char letter) { return (letter & 0xC0) != 0x80; }));
        return {finishedLines + lines + 1, letters + 1 + (last == passed.npos ? finishedColumn : 0)};
    }

    [[noreturn]] void fail(std::string_view key, std::string_view message = {}) const {
        const XmlPosition place = where();
        std::string detail = std::to_string(place.line) + ":" + std::to_string(place.column);
        if (!message.empty()) detail.append(" ").append(message);
        detail::fail(key, std::move(detail));
    }

    void begin() {
        opened = true;
        Bytes head(probeSize);
        std::size_t used = 0;
        while (used < head.size()) {
            detail::checkStop(options.stop);
            const std::size_t count = detail::need(input.read(std::span(head).subspan(used)));
            if (!count) break;
            used += count;
        }
        head.resize(used);
        Encoding encoding = Encoding::Utf8;
        const DetectedEncoding detected = detectEncoding(ByteView(head).first(std::min<std::size_t>(used, 4)));
        if (options.encoding) {
            encoding = *options.encoding;
        } else if (detected.bom) {
            encoding = detected.encoding;
        } else if (used >= 4 && head[0] == '<' && head[1] == 0) {
            encoding = Encoding::Utf16Le;
        } else if (used >= 4 && head[0] == 0 && head[1] == '<') {
            encoding = Encoding::Utf16Be;
        } else if (const std::string name = declaredEncoding(asText(head)); !name.empty()) {
            const auto known = encodingFromName(name);
            if (!known) detail::fail("xml.encoding", name);
            encoding = *known == Encoding::Utf16Le || *known == Encoding::Utf16Be ? Encoding::Utf8 : *known;
        }
        prefixed.emplace(std::move(head), input);
        decoded.emplace(*prefixed, encoding);
    }

    bool load() {
        if (ended) return false;
        detail::checkStop(options.stop);
        if (position) {
            const std::string_view passed = std::string_view(buffer).substr(0, position);
            const XmlPosition place = where();
            finishedLines = place.line - 1;
            finishedColumn = place.column - 1;
            buffer.erase(0, passed.size());
            position = 0;
        }
        const std::size_t kept = buffer.size();
        if (kept > options.maxTokenBytes) fail("too_large", "token");
        buffer.resize(kept + chunkSize);
        std::size_t count = 0;
        while (count < chunkSize) {
            auto* const target = reinterpret_cast<std::uint8_t*>(buffer.data()) + kept + count;
            const std::size_t part = detail::need(decoded->read({target, chunkSize - count}));
            if (!part) break;
            count += part;
        }
        buffer.resize(kept + count);
        if (!options.recover && decoded->invalidSequences()) {
            position = std::min(buffer.find("\xEF\xBF\xBD", kept), buffer.size());
            fail("xml.characters");
        }
        if (!count) {
            ended = true;
            return false;
        }
        normalizeLines(kept);
        return true;
    }

    void normalizeLines(std::size_t start) {
        if (afterReturn && buffer[start] == '\n') buffer.erase(start, 1);
        afterReturn = !buffer.empty() && buffer.back() == '\r';
        std::size_t source = buffer.find('\r', start);
        if (source == buffer.npos) return;
        std::size_t target = source;
        for (; source < buffer.size(); ++source) {
            if (buffer[source] == '\r') {
                buffer[target++] = '\n';
                if (source + 1 < buffer.size() && buffer[source + 1] == '\n') ++source;
            } else {
                buffer[target++] = buffer[source];
            }
        }
        buffer.resize(target);
    }

    bool available(std::size_t count) {
        while (buffer.size() - position < count) {
            if (!load()) return false;
        }
        return true;
    }

    char peek() {
        if (!available(1)) fail("truncated");
        return buffer[position];
    }

    bool startsWith(std::string_view expected) {
        return available(expected.size()) && std::string_view(buffer).substr(position, expected.size()) == expected;
    }

    void expect(char letter, std::string_view message) {
        if (peek() != letter) fail("xml.syntax", message);
        ++position;
    }

    bool skipSpaces() {
        bool skipped = false;
        while (available(1) && isXmlSpace(buffer[position])) {
            ++position;
            skipped = true;
        }
        return skipped;
    }

    void readName(std::string& name) {
        if (!isNameStart(peek())) fail("xml.syntax", "name");
        std::size_t length = 1;
        while (true) {
            while (position + length < buffer.size() && isNameLetter(buffer[position + length])) ++length;
            if (length > maxNameLength) fail("xml.syntax", "name length");
            if (position + length < buffer.size() || !available(length + 1)) break;
        }
        name.assign(buffer, position, length);
        position += length;
    }

    std::size_t findAhead(std::string_view mark) {
        std::size_t searched = 0;
        while (true) {
            const std::size_t found = buffer.find(mark, position + searched);
            if (found != buffer.npos) return found - position;
            const std::size_t have = buffer.size() - position;
            searched = have >= mark.size() ? have - mark.size() + 1 : 0;
            if (!available(have + 1)) fail("truncated");
        }
    }

    void checkCharacters(std::string& value, std::size_t start) {
        const auto bad = std::find_if(value.begin() + static_cast<std::ptrdiff_t>(start), value.end(), isBadControl);
        if (bad == value.end()) return;
        if (!options.recover) fail("xml.characters");
        value.erase(std::remove_if(bad, value.end(), isBadControl), value.end());
    }

    void readReference(std::string& output) {
        std::size_t length = 1;
        while (available(length + 1) && buffer[position + length] != ';' && length < 64
            && (isNameLetter(buffer[position + length]) || buffer[position + length] == '#')) ++length;
        if (!available(length + 1) || buffer[position + length] != ';' || length == 1) {
            if (!options.recover) fail("xml.syntax", "reference");
            output += '&';
            ++position;
            return;
        }
        const std::string_view name = std::string_view(buffer).substr(position + 1, length - 1);
        if (name[0] == '#') {
            const bool hexadecimal = name.size() > 1 && name[1] == 'x';
            std::uint32_t code = 0;
            bool valid = name.size() > (hexadecimal ? 2u : 1u);
            for (const char letter : name.substr(hexadecimal ? 2 : 1)) {
                const char small = detail::lower(letter);
                unsigned digit = 0;
                if (detail::isDigit(letter)) digit = static_cast<unsigned>(letter - '0');
                else if (hexadecimal && small >= 'a' && small <= 'f') digit = static_cast<unsigned>(small - 'a' + 10);
                else valid = false;
                code = std::min<std::uint32_t>(code * (hexadecimal ? 16u : 10u) + digit, 0x110000);
            }
            if (!valid || !isXmlCharacter(code)) {
                if (!options.recover) fail("xml.characters", name);
            } else {
                detail::appendUtf8(output, code);
            }
        } else if (name == "lt") {
            output += '<';
        } else if (name == "gt") {
            output += '>';
        } else if (name == "amp") {
            output += '&';
        } else if (name == "quot") {
            output += '"';
        } else if (name == "apos") {
            output += '\'';
        } else {
            const detail::NamedEntity* entity = options.htmlEntities || options.recover ? detail::findEntity(name) : nullptr;
            if (entity) {
                detail::appendUtf8(output, entity->first);
                if (entity->second) detail::appendUtf8(output, entity->second);
            } else if (options.recover) {
                output.append(buffer, position, length + 1);
            } else {
                fail("xml.entity", name);
            }
        }
        position += length + 1;
    }

    void readValue(std::string& value) {
        value.clear();
        const char quote = peek();
        if (quote != '"' && quote != '\'') fail("xml.syntax", "attribute value");
        ++position;
        while (true) {
            if (!available(1)) fail("truncated");
            std::size_t end = position;
            while (end < buffer.size() && buffer[end] != quote && buffer[end] != '&' && buffer[end] != '<'
                && static_cast<unsigned char>(buffer[end]) >= 0x20) ++end;
            value.append(buffer, position, end - position);
            position = end;
            if (value.size() > options.maxTokenBytes) fail("too_large", "attribute");
            if (end == buffer.size()) continue;
            const char letter = buffer[end];
            if (letter == quote) {
                ++position;
                return;
            }
            if (letter == '&') {
                readReference(value);
            } else if (letter == '<') {
                if (!options.recover) fail("xml.syntax", "attribute value");
                value += '<';
                ++position;
            } else {
                if (isXmlSpace(letter)) value += ' ';
                else if (!options.recover) fail("xml.characters");
                ++position;
            }
        }
    }

    std::string_view lookup(std::string_view prefix) const {
        if (prefix == "xml") return xmlNamespaceUri;
        if (prefix == "xmlns") return xmlnsNamespaceUri;
        if (const auto place = namespaces.find(prefix); place != namespaces.end()) return place->second.back();
        if (!prefix.empty() && !options.recover) fail("xml.namespace", prefix);
        return {};
    }

    void bind(std::string prefix, const std::string& uri, std::size_t depth) {
        namespaces[prefix].push_back(uri);
        bindings.push_back({std::move(prefix), depth});
    }

    void unbind() {
        while (!bindings.empty() && bindings.back().depth > open.size()) {
            const auto place = namespaces.find(bindings.back().prefix);
            place->second.pop_back();
            if (place->second.empty()) namespaces.erase(place);
            bindings.pop_back();
        }
    }

    void resolve(std::string_view name, std::string& uri, bool isAttribute) const {
        const std::size_t colon = name.find(':');
        if (colon == name.npos) {
            if (name == "xmlns" && isAttribute) uri = xmlnsNamespaceUri;
            else if (isAttribute) uri.clear();
            else uri = lookup({});
            return;
        }
        if (!options.recover && (colon == 0 || colon + 1 == name.size() || name.find(':', colon + 1) != name.npos)) fail("xml.syntax", "name");
        uri = lookup(name.substr(0, colon));
    }

    void checkDuplicates() {
        const auto same = [&](const XmlAttribute& left, const XmlAttribute& right) {
            return left.name == right.name || (!left.uri.empty() && left.uri == right.uri && left.localName() == right.localName());
        };
        const auto duplicate = [&](std::string_view name) {
            if (!options.recover) fail("xml.duplicate_attribute", name);
        };
        if (attributes.size() <= 12) {
            for (std::size_t index = 1; index < attributes.size(); ++index) {
                for (std::size_t other = 0; other < index; ++other) {
                    if (same(attributes[index], attributes[other])) duplicate(attributes[index].name);
                }
            }
            return;
        }
        std::vector<std::pair<std::string_view, std::string_view>> names;
        for (const auto& attribute : attributes) {
            names.emplace_back(attribute.uri, attribute.uri.empty() ? std::string_view(attribute.name) : attribute.localName());
        }
        std::sort(names.begin(), names.end());
        const auto found = std::adjacent_find(names.begin(), names.end());
        if (found != names.end()) duplicate(found->second);
    }

    void releaseAttributes() {
        for (auto& attribute : attributes) {
            if (spare.size() < 64 && attribute.value.capacity() < 4096) spare.push_back(std::move(attribute));
        }
        attributes.clear();
    }

    XmlEvent readStart() {
        ++position;
        if (rootSeen && open.empty()) fail("xml.syntax", "second root");
        if (open.size() >= options.maxDepth) fail("xml.depth");
        rootSeen = true;
        readName(elementName);
        releaseAttributes();
        const std::size_t depth = open.size() + 1;
        while (true) {
            const bool spaced = skipSpaces();
            const char letter = peek();
            if (letter == '>') {
                ++position;
                break;
            }
            if (letter == '/') {
                ++position;
                expect('>', "tag");
                pendingEnd = true;
                break;
            }
            if (!spaced && !options.recover) fail("xml.syntax", "attribute");
            if (attributes.size() >= maxAttributes) fail("too_large", "attributes");
            XmlAttribute attribute;
            if (!spare.empty()) {
                attribute = std::move(spare.back());
                spare.pop_back();
            }
            readName(attribute.name);
            skipSpaces();
            expect('=', "attribute");
            skipSpaces();
            readValue(attribute.value);
            if (attribute.name == "xmlns") bind({}, attribute.value, depth);
            else if (attribute.name.starts_with("xmlns:")) bind(attribute.name.substr(6), attribute.value, depth);
            attributes.push_back(std::move(attribute));
        }
        resolve(elementName, elementUri, false);
        for (auto& attribute : attributes) resolve(attribute.name, attribute.uri, true);
        checkDuplicates();
        open.push_back(elementName);
        return XmlEvent::StartElement;
    }

    XmlEvent closeElement() {
        resolve(open.back(), elementUri, false);
        elementName = std::move(open.back());
        open.pop_back();
        unbind();
        releaseAttributes();
        return XmlEvent::EndElement;
    }

    XmlEvent readEnd() {
        position += 2;
        std::string name;
        readName(name);
        if (open.empty() || open.back() != name) fail("xml.mismatched_tag", name);
        skipSpaces();
        expect('>', "end tag");
        return closeElement();
    }

    void readDelimited(std::size_t skip, std::string_view mark) {
        position += skip;
        const std::size_t length = findAhead(mark);
        if (length > options.maxTokenBytes) fail("too_large", "token");
        text.append(buffer, position, length);
        position += length + mark.size();
    }

    void skipDoctype() {
        if (rootSeen) fail("xml.syntax", "doctype");
        position += 9;
        int brackets = 0;
        while (true) {
            const char letter = peek();
            if (letter == '"' || letter == '\'') {
                ++position;
                position += findAhead({&letter, 1}) + 1;
            } else if (letter == '<' && startsWith("<!--")) {
                position += 4;
                position += findAhead("-->") + 3;
            } else if (letter == '<' && startsWith("<?")) {
                position += findAhead("?>") + 2;
            } else {
                ++position;
                if (letter == '[') ++brackets;
                else if (letter == ']') --brackets;
                else if (letter == '>' && brackets <= 0) return;
            }
        }
    }

    bool readText() {
        const bool inside = !open.empty();
        while (available(1)) {
            const std::size_t start = position;
            std::size_t end = start;
            while (end < buffer.size() && buffer[end] != '<' && buffer[end] != '&'
                && (static_cast<unsigned char>(buffer[end]) >= 0x20 || isXmlSpace(buffer[end]))) ++end;
            if (!inside) {
                for (std::size_t index = start; index < end; ++index) {
                    if (!isXmlSpace(buffer[index])) {
                        position = index;
                        fail("xml.syntax", "text outside root");
                    }
                }
            } else {
                text.append(buffer, start, end - start);
            }
            position = end;
            if (text.size() > options.maxTokenBytes) fail("too_large", "text");
            if (options.textChunkBytes && text.size() >= options.textChunkBytes) return true;
            if (end == buffer.size()) continue;
            const char letter = buffer[end];
            if (letter == '&') {
                if (!inside) fail("xml.syntax", "text outside root");
                readReference(text);
            } else if (letter == '<') {
                if (!inside || !startsWith("<![CDATA[")) return !text.empty();
                const std::size_t before = text.size();
                readDelimited(9, "]]>");
                checkCharacters(text, before);
            } else {
                if (!options.recover) fail("xml.characters");
                ++position;
            }
        }
        return !text.empty();
    }

    XmlEvent next() {
        if (!opened) {
            begin();
            available(1);
            if (startsWith("<?xml") && available(6) && isXmlSpace(buffer[position + 5])) position += findAhead("?>") + 2;
        }
        text.clear();
        if (pendingEnd) {
            pendingEnd = false;
            return closeElement();
        }
        while (true) {
            if (readText()) return XmlEvent::Text;
            if (!available(1)) {
                if (!open.empty()) fail("truncated");
                if (!rootSeen) fail("xml.empty");
                finished = true;
                return XmlEvent::EndDocument;
            }
            if (!available(2)) fail("truncated");
            const char letter = buffer[position + 1];
            if (letter == '/') return readEnd();
            if (letter == '?') {
                position += 2;
                readName(elementName);
                skipSpaces();
                readDelimited(0, "?>");
                if (asciiLower(elementName) == "xml" && !options.recover) fail("xml.syntax", "declaration");
                return XmlEvent::ProcessingInstruction;
            }
            if (letter != '!') return readStart();
            if (startsWith("<!--")) {
                readDelimited(4, "-->");
                checkCharacters(text, 0);
                return XmlEvent::Comment;
            }
            if (!startsWith("<!DOCTYPE")) fail("xml.syntax", "markup");
            skipDoctype();
        }
    }
};

XmlReader::XmlReader(ByteSource& input, XmlOptions options) : state_(std::make_unique<State>(input, std::move(options))) {}
XmlReader::~XmlReader() = default;

Result<XmlEvent> XmlReader::next() {
    if (state_->failure) return *state_->failure;
    if (state_->finished) return XmlEvent::EndDocument;
    auto result = detail::guarded([&] { return state_->next(); });
    if (!result) state_->failure = result.error();
    return result;
}

std::string_view XmlReader::name() const { return state_->elementName; }

std::string_view XmlReader::localName() const {
    const std::string_view name = state_->elementName;
    return name.substr(name.find(':') + 1);
}

std::string_view XmlReader::namespaceUri() const { return state_->elementUri; }
const std::vector<XmlAttribute>& XmlReader::attributes() const { return state_->attributes; }

std::optional<std::string_view> XmlReader::attribute(std::string_view localName, std::string_view uri) const {
    for (const auto& attribute : state_->attributes) {
        if (attribute.localName() == localName && attribute.uri == uri) return attribute.value;
    }
    return std::nullopt;
}

std::string_view XmlReader::text() const { return state_->text; }
std::size_t XmlReader::depth() const { return state_->open.size(); }
XmlPosition XmlReader::position() const { return state_->where(); }

Result<std::string> XmlReader::readElementText() {
    return detail::guarded([&] {
        std::string result;
        for (std::size_t level = 1; level;) {
            const XmlEvent event = detail::need(next());
            if (event == XmlEvent::StartElement) ++level;
            else if (event == XmlEvent::EndElement) --level;
            else if (event == XmlEvent::Text) result += text();
            else if (event == XmlEvent::EndDocument) detail::fail("xml.no_element");
            if (result.size() > state_->options.maxTokenBytes) detail::fail("too_large", "text");
        }
        return result;
    });
}

Status XmlReader::skipElement() {
    return detail::guarded([&] {
        for (std::size_t level = 1; level;) {
            const XmlEvent event = detail::need(next());
            if (event == XmlEvent::StartElement) ++level;
            else if (event == XmlEvent::EndElement) --level;
            else if (event == XmlEvent::EndDocument) detail::fail("xml.no_element");
        }
    });
}

const XmlNode* XmlNode::child(std::string_view localName) const {
    for (const XmlNode& node : children) {
        if (node.kind == Kind::Element && node.localName() == localName) return &node;
    }
    return nullptr;
}

std::optional<std::string_view> XmlNode::attribute(std::string_view localName) const {
    for (const auto& attribute : attributes) {
        if (attribute.localName() == localName && attribute.uri != xmlnsNamespaceUri) return attribute.value;
    }
    return std::nullopt;
}

std::string XmlNode::textContent() const {
    if (kind == Kind::Text) return text;
    std::string result;
    for (const XmlNode& node : children) {
        if (node.kind != Kind::Comment) result += node.textContent();
    }
    return result;
}

Result<XmlNode> parseXml(ByteSource& input, const XmlTreeOptions& options) {
    class LimitedSource final : public ByteSource {
    public:
        LimitedSource(ByteSource& input, std::uint64_t limit) : input_(input), limit_(limit) {}
        Result<std::size_t> read(std::span<std::uint8_t> buffer) override {
            auto count = input_.read(buffer);
            if (count && *count > limit_ - used_) return Error{"error.formats.too_large", std::to_string(limit_)};
            if (count) used_ += *count;
            return count;
        }

    private:
        ByteSource& input_;
        std::uint64_t limit_;
        std::uint64_t used_ = 0;
    };
    return detail::guarded([&] {
        LimitedSource limited(input, options.maxBytes);
        XmlOptions settings = options.reader;
        settings.textChunkBytes = 0;
        XmlReader reader(limited, settings);
        std::vector<XmlNode> open(1);
        std::uint64_t nodes = 0;
        while (true) {
            detail::checkStop(settings.stop);
            const XmlEvent event = detail::need(reader.next());
            const bool keepComment = event == XmlEvent::Comment && options.comments && open.size() > 1;
            if (event == XmlEvent::StartElement || event == XmlEvent::Text || keepComment) {
                if (nodes == options.maxNodes) {
                    throw detail::Failure{{"error.formats.too_large", std::to_string(options.maxNodes)}};
                }
                ++nodes;
            }
            switch (event) {
            case XmlEvent::StartElement:
                open.push_back({XmlNode::Kind::Element, std::string(reader.name()), std::string(reader.namespaceUri()), {}, reader.attributes(), {}});
                break;
            case XmlEvent::EndElement: {
                XmlNode node = std::move(open.back());
                open.pop_back();
                open.back().children.push_back(std::move(node));
                break;
            }
            case XmlEvent::Text:
                open.back().children.push_back({XmlNode::Kind::Text, {}, {}, std::string(reader.text()), {}, {}});
                break;
            case XmlEvent::Comment:
                if (keepComment) {
                    open.back().children.push_back({XmlNode::Kind::Comment, {}, {}, std::string(reader.text()), {}, {}});
                }
                break;
            case XmlEvent::ProcessingInstruction:
                break;
            case XmlEvent::EndDocument:
                return std::move(open.front().children.front());
            }
        }
    });
}

Result<XmlNode> parseXml(ByteView input, const XmlTreeOptions& options) {
    MemorySource source(input);
    return parseXml(source, options);
}

}
