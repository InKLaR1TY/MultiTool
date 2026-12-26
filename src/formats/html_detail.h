#pragma once

#include "html.h"

#include <initializer_list>

namespace mt::formats::detail {

bool oneOf(std::string_view name, std::initializer_list<std::string_view> names);
bool isVoidElement(std::string_view name);
bool isRawTextElement(std::string_view name);
bool isHeading(std::string_view name);
bool isBlockElement(std::string_view name);
bool isHidden(const HtmlNode& node);
std::string collapseSpaces(std::string_view text);
bool isSafeLink(std::string_view url);
bool isExternalUrl(std::string_view url);

}
