#pragma once

#include <string_view>

namespace mt::web {

inline constexpr std::wstring_view pageAddress = L"https://multitool.local/index.html";

bool allowedPage(std::wstring_view uri);

}
