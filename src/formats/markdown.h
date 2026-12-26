#pragma once

#include "html.h"

#include <stop_token>
#include <string>
#include <string_view>

namespace mt::formats {

enum class RawHtml { Sanitize, Keep, Escape };

struct MarkdownOptions {
    RawHtml rawHtml = RawHtml::Sanitize;
    bool tables = true;
    bool taskLists = true;
    bool strikethrough = true;
    bool footnotes = true;
    bool autolinks = true;
    bool externalImages = false;
    std::size_t maxBytes = std::size_t{64} << 20;
    std::stop_token stop;
};

struct ToMarkdownOptions {
    std::size_t maxBytes = std::size_t{128} << 20;
    std::stop_token stop;
};

Result<std::string> markdownToHtml(std::string_view utf8, const MarkdownOptions& options = {});
Result<std::string> htmlToMarkdown(std::string_view html, const ToMarkdownOptions& options = {});
std::string htmlToMarkdown(const HtmlNode& node);

}
