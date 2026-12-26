#pragma once

#include "encoding.h"

#include <optional>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

namespace mt::formats {

struct HtmlAttribute {
    std::string name;
    std::string value;
};

enum class HtmlTokenKind { StartTag, EndTag, Text, Comment, Doctype, End };

struct HtmlToken {
    HtmlTokenKind kind = HtmlTokenKind::End;
    std::string name;
    std::string text;
    std::vector<HtmlAttribute> attributes;
    bool selfClosing = false;
};

class HtmlTokenizer {
public:
    explicit HtmlTokenizer(std::string_view utf8) : html_(utf8) {}
    const HtmlToken& next();

private:
    bool readTag(bool closing);
    void readMarkup();
    void readRawText();
    void readAttribute();
    void addText(std::string_view raw, bool entities);

    std::string_view html_;
    std::size_t position_ = 0;
    std::string rawName_;
    HtmlToken token_;
};

struct HtmlNode {
    enum class Kind { Document, Element, Text, Comment, Doctype };

    Kind kind = Kind::Element;
    std::string name;
    std::string text;
    std::vector<HtmlAttribute> attributes;
    std::vector<HtmlNode> children;

    bool is(std::string_view element) const { return kind == Kind::Element && name == element; }
    const HtmlNode* find(std::string_view element) const;
    std::optional<std::string_view> attribute(std::string_view name) const;
    std::string textContent() const;
};

struct HtmlParseOptions {
    bool fragment = false;
    std::size_t maxBytes = std::size_t{128} << 20;
    std::size_t maxDepth = 256;
    std::stop_token stop;
};

Result<DecodedText> decodeHtml(ByteView bytes);
Result<HtmlNode> parseHtml(std::string_view utf8, const HtmlParseOptions& options = {});
std::string writeHtml(const HtmlNode& node);
std::string escapeHtml(std::string_view text);

struct HtmlTextOptions {
    std::string cellSeparator = "\t";
    std::string bullet = "- ";
    bool linkTargets = false;
    bool imageDescriptions = false;
};

std::string htmlToText(const HtmlNode& node, const HtmlTextOptions& options = {});

struct HtmlSanitizeOptions {
    bool externalResources = false;
    bool relativeResources = true;
    bool styles = true;
};

struct SanitizedHtml {
    HtmlNode document;
    std::uint64_t removedElements = 0;
    std::uint64_t removedAttributes = 0;
    std::uint64_t blockedResources = 0;
};

Result<SanitizedHtml> sanitizeHtml(const HtmlNode& document, const HtmlSanitizeOptions& options = {});

}
