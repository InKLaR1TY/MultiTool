#pragma once

#include <optional>
#include <string>
#include <string_view>

namespace mt::system {

std::optional<std::wstring> reverseName(const std::wstring& address);
bool hostText(std::wstring_view host);
bool addressText(const std::string& text);

}
