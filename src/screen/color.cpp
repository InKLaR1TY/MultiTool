#include "color.h"

#include <algorithm>
#include <cmath>
#include <format>

namespace mt::screen {

std::string colorText(std::uint32_t color, std::string_view format) {
    const int red = (color >> 16) & 255, green = (color >> 8) & 255, blue = color & 255;
    if (format == "rgb") return std::format("rgb({}, {}, {})", red, green, blue);
    const double r = red / 255.0, g = green / 255.0, b = blue / 255.0;
    const double high = std::max({r, g, b}), low = std::min({r, g, b}), span = high - low;
    const auto percent = [](double value) { return static_cast<int>(std::lround(value * 100)); };
    if (format == "cmyk") {
        if (high == 0) return "cmyk(0%, 0%, 0%, 100%)";
        return std::format("cmyk({}%, {}%, {}%, {}%)", percent((high - r) / high), percent((high - g) / high),
            percent((high - b) / high), percent(1 - high));
    }
    if (format == "hsl" || format == "hsv") {
        double hue = 0;
        if (span > 0) {
            if (high == r) hue = std::fmod((g - b) / span + 6, 6);
            else if (high == g) hue = (b - r) / span + 2;
            else hue = (r - g) / span + 4;
        }
        const int degrees = static_cast<int>(std::lround(hue * 60)) % 360;
        if (format == "hsv") return std::format("hsv({}, {}%, {}%)", degrees, percent(high > 0 ? span / high : 0), percent(high));
        const double light = (high + low) / 2;
        const double saturation = span > 0 ? span / (1 - std::abs(2 * light - 1)) : 0;
        return std::format("hsl({}, {}%, {}%)", degrees, percent(saturation), percent(light));
    }
    return std::format("#{:02X}{:02X}{:02X}", red, green, blue);
}

}
