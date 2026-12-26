#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace mt::screen {

inline constexpr std::array<std::string_view, 5> colorFormats{"hex", "rgb", "hsl", "hsv", "cmyk"};
std::string colorText(std::uint32_t color, std::string_view format);

}
