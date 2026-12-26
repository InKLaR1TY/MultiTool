#pragma once

#include "markdown.h"

#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <set>

namespace mt::formats::detail {

struct LinkTarget {
    std::string url;
    std::string title;
};

struct MarkdownReferences {
    std::map<std::string, LinkTarget> links;
    std::set<std::string> footnotes;
    mutable std::size_t expansionLeft = 0;
};

struct Inline {
    enum class Kind { Root, Text, SoftBreak, HardBreak, Code, Html, Emphasis, Strong, Strike, Link, Image, Footnote };

    Kind kind = Kind::Text;
    std::string text;
    std::string url;
    std::string title;
    Inline* parent = nullptr;
    Inline* previous = nullptr;
    Inline* next = nullptr;
    Inline* first = nullptr;
    Inline* last = nullptr;

    void append(Inline* child);
    void insertAfter(Inline* sibling);
    void unlink();
};

struct InlineTree {
    std::deque<Inline> nodes;
    Inline* root = nullptr;
};

InlineTree parseInlines(std::string_view text, const MarkdownReferences& references, const MarkdownOptions& options);
std::size_t parseReference(std::string_view text, MarkdownReferences& references);
std::string normalizeLabel(std::string_view label);
std::size_t decodeStrictEntity(std::string_view text, std::size_t position, std::string& output);
std::string unescapeMarkdown(std::string_view text);
std::size_t matchOpenTag(std::string_view text, std::size_t position);
std::size_t matchCloseTag(std::string_view text, std::size_t position);
bool isAsciiPunctuation(char letter);

}
