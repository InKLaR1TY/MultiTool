#include "background_parts.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace mt::converters::background {
namespace {

using Color = std::array<float, 3>;

template<class Pixel>
Color sample(int size, int target, Pixel pixel) {
    constexpr int side = backgroundSide;
    if (size <= side) {
        const float at = std::clamp((target + 0.5f) * size / side - 0.5f, 0.0f, static_cast<float>(size - 1));
        const int left = static_cast<int>(at);
        const auto a = pixel(left), b = pixel(std::min(left + 1, size - 1));
        return {std::lerp(a[0], b[0], at - left), std::lerp(a[1], b[1], at - left), std::lerp(a[2], b[2], at - left)};
    }
    const auto start = std::int64_t(target) * size, end = start + size;
    Color sum{};
    for (int i = static_cast<int>(start / side); std::int64_t(i) * side < end; ++i) {
        const auto at = std::int64_t(i) * side;
        const auto weight = static_cast<float>(std::min(end, at + side) - std::max(start, at));
        const auto value = pixel(i);
        for (int c = 0; c < 3; ++c) sum[c] += value[c] * weight;
    }
    for (auto& value : sum) value /= static_cast<float>(size);
    return sum;
}

}

std::vector<float> modelInput(const Image& image, std::stop_token stop) {
    constexpr int side = backgroundSide;
    const bool across = image.width >= image.height;
    const int longSide = across ? image.width : image.height;
    const int shortSide = across ? image.height : image.width;
    std::vector<Color> reduced(std::size_t(shortSide) * side);
    for (int row = 0; row < shortSide; ++row) {
        stopIfAsked(stop);
        for (int column = 0; column < side; ++column) {
            reduced[std::size_t(row) * side + column] = sample(longSide, column, [&](int i) {
                const auto x = across ? i : row, y = across ? row : i;
                const auto* pixel = image.bgra.data() + (std::size_t(y) * image.width + x) * 4;
                const float alpha = pixel[3] / 255.0f;
                return Color{std::lerp(127.0f, float(pixel[2]), alpha), std::lerp(127.0f, float(pixel[1]), alpha), std::lerp(127.0f, float(pixel[0]), alpha)};
            });
        }
    }
    std::vector<float> rgb(3 * side * side);
    for (int y = 0; y < side; ++y) {
        stopIfAsked(stop);
        for (int x = 0; x < side; ++x) {
            const int row = across ? y : x, column = across ? x : y;
            const auto color = sample(shortSide, row, [&](int i) { return reduced[std::size_t(i) * side + column]; });
            std::ranges::copy(color, rgb.begin() + 3 * (y * side + x));
        }
    }
    return rgb;
}

}
