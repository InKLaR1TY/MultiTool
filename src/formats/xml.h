#pragma once

#include "encoding.h"
#include "io.h"

#include <optional>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

namespace mt::formats {

inline constexpr std::string_view xmlNamespaceUri = "http://www.w3.org/XML/1998/namespace";
inline constexpr std::string_view xmlnsNamespaceUri = "http://www.w3.org/2000/xmlns/";

enum class XmlEvent { StartElement, EndElement, Text, Comment, ProcessingInstruction, EndDocument };

struct XmlAttribute {
    std::string name;
    std::string uri;
    std::string value;

    std::string_view localName() const { return std::string_view(name).substr(name.find(':') + 1); }
};

struct XmlPosition {
    std::uint64_t line = 1;
    std::uint64_t column = 1;
};

struct XmlOptions {
    std::optional<Encoding> encoding;
    bool recover = false;
    bool htmlEntities = false;
    std::size_t maxDepth = 512;
    std::size_t maxTokenBytes = std::size_t{256} << 20;
    std::size_t textChunkBytes = 0;
    std::stop_token stop;
};

class XmlReader {
public:
    explicit XmlReader(ByteSource& input, XmlOptions options = {});
    ~XmlReader();
    XmlReader(const XmlReader&) = delete;
    XmlReader& operator=(const XmlReader&) = delete;

    Result<XmlEvent> next();
    std::string_view name() const;
    std::string_view localName() const;
    std::string_view namespaceUri() const;
    const std::vector<XmlAttribute>& attributes() const;
    std::optional<std::string_view> attribute(std::string_view localName, std::string_view uri = {}) const;
    std::string_view text() const;
    std::size_t depth() const;
    XmlPosition position() const;

    Result<std::string> readElementText();
    Status skipElement();

private:
    struct State;
    std::unique_ptr<State> state_;
};

struct XmlWriteOptions {
    bool declaration = true;
    bool standalone = false;
    unsigned indent = 0;
};

class XmlWriter {
public:
    explicit XmlWriter(ByteSink& output, XmlWriteOptions options = {});
    ~XmlWriter();
    XmlWriter(const XmlWriter&) = delete;
    XmlWriter& operator=(const XmlWriter&) = delete;

    XmlWriter& start(std::string_view name);
    XmlWriter& attribute(std::string_view name, std::string_view value);
    XmlWriter& text(std::string_view value);
    XmlWriter& cdata(std::string_view value);
    XmlWriter& comment(std::string_view value);
    XmlWriter& processingInstruction(std::string_view target, std::string_view value);
    XmlWriter& end();
    XmlWriter& element(std::string_view name, std::string_view text);
    Status finish();
    std::uint64_t replacedCharacters() const;

private:
    struct State;
    std::unique_ptr<State> state_;
};

struct XmlNode {
    enum class Kind { Element, Text, Comment };

    Kind kind = Kind::Element;
    std::string name;
    std::string uri;
    std::string text;
    std::vector<XmlAttribute> attributes;
    std::vector<XmlNode> children;

    std::string_view localName() const { return std::string_view(name).substr(name.find(':') + 1); }
    const XmlNode* child(std::string_view localName) const;
    std::optional<std::string_view> attribute(std::string_view localName) const;
    std::string textContent() const;
};

struct XmlTreeOptions {
    XmlOptions reader;
    std::uint64_t maxBytes = std::uint64_t{64} << 20;
    bool comments = false;
    std::uint64_t maxNodes = 1000000;
};

Result<XmlNode> parseXml(ByteSource& input, const XmlTreeOptions& options = {});
Result<XmlNode> parseXml(ByteView input, const XmlTreeOptions& options = {});
void writeXml(XmlWriter& writer, const XmlNode& node);

std::string escapeXml(std::string_view text);

}
