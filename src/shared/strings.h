#pragma once

#include <optional>
#include <string>
#include <string_view>

namespace mt {

std::optional<std::wstring> utf8ToWide(std::string_view text);
std::optional<std::string> wideToUtf8(std::wstring_view text);
std::string asciiLower(std::string_view text);
bool equalsIgnoreCase(std::wstring_view left, std::wstring_view right);

}
