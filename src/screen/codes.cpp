#include "codes.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace mt::screen {
namespace {

std::vector<std::uint8_t> luminance(const Image& image) {
    std::vector<std::uint8_t> gray(image.pixels.size());
    std::ranges::transform(image.pixels, gray.begin(), [](std::uint32_t color) {
        return static_cast<std::uint8_t>((((color >> 16) & 255) * 77 + ((color >> 8) & 255) * 150 + (color & 255) * 29) >> 8);
    });
    return gray;
}

Bits global(const Image& image, const std::vector<std::uint8_t>& gray) {
    std::array<std::uint64_t, 256> histogram{};
    for (const auto value : gray) ++histogram[value];
    double sum = 0;
    for (int i = 0; i < 256; ++i) sum += static_cast<double>(i) * histogram[i];
    double below = 0, count = 0, best = -1;
    int threshold = 128;
    for (int i = 0; i < 255; ++i) {
        count += static_cast<double>(histogram[i]);
        below += static_cast<double>(i) * histogram[i];
        const double rest = static_cast<double>(gray.size()) - count;
        if (!count || !rest) continue;
        const double gap = below / count - (sum - below) / rest;
        const double score = count * rest * gap * gap;
        if (score > best) {
            best = score;
            threshold = i;
        }
    }
    Bits bits{image.width, image.height, std::vector<std::uint8_t>(gray.size())};
    std::ranges::transform(gray, bits.dark.begin(), [threshold](std::uint8_t value) { return std::uint8_t(value <= threshold); });
    return bits;
}

Bits adaptive(const Image& image, const std::vector<std::uint8_t>& gray) {
    const int width = image.width, height = image.height;
    std::vector<std::uint32_t> sums(static_cast<std::size_t>(width + 1) * (height + 1));
    for (int y = 0; y < height; ++y) {
        std::uint32_t row = 0;
        for (int x = 0; x < width; ++x) {
            row += gray[static_cast<std::size_t>(y) * width + x];
            sums[static_cast<std::size_t>(y + 1) * (width + 1) + x + 1] = sums[static_cast<std::size_t>(y) * (width + 1) + x + 1] + row;
        }
    }
    const int radius = std::clamp(std::min(width, height) / 12, 12, 60);
    Bits bits{width, height, std::vector<std::uint8_t>(gray.size())};
    for (int y = 0; y < height; ++y) {
        const int top = std::max(0, y - radius), bottom = std::min(height, y + radius + 1);
        for (int x = 0; x < width; ++x) {
            const int left = std::max(0, x - radius), right = std::min(width, x + radius + 1);
            const auto corner = [&](int px, int py) { return sums[static_cast<std::size_t>(py) * (width + 1) + px]; };
            const std::uint32_t sum = corner(right, bottom) - corner(left, bottom) - corner(right, top) + corner(left, top);
            const int mean = static_cast<int>(sum / ((right - left) * (bottom - top)));
            bits.dark[static_cast<std::size_t>(y) * width + x] = gray[static_cast<std::size_t>(y) * width + x] + 8 < mean;
        }
    }
    return bits;
}

Bits inverted(Bits bits) {
    for (auto& value : bits.dark) value = !value;
    return bits;
}

Image halved(const Image& image) {
    Image result(image.width / 2, image.height / 2);
    for (int y = 0; y < result.height; ++y) for (int x = 0; x < result.width; ++x) {
        std::uint32_t red = 0, green = 0, blue = 0;
        for (int k = 0; k < 4; ++k) {
            const auto color = image.at(x * 2 + (k & 1), y * 2 + (k >> 1));
            red += (color >> 16) & 255;
            green += (color >> 8) & 255;
            blue += color & 255;
        }
        result.at(x, y) = 0xFF000000u | (red / 4) << 16 | (green / 4) << 8 | blue / 4;
    }
    return result;
}

void merge(std::vector<Code>& codes, std::vector<Code> more) {
    for (auto& code : more) if (std::ranges::find(codes, code) == codes.end()) codes.push_back(std::move(code));
}

std::vector<Code> attempt(const Image& image) {
    const auto gray = luminance(image);
    std::vector<Code> codes;
    for (const auto& bits : {global(image, gray), adaptive(image, gray)}) {
        merge(codes, readQr(bits));
        merge(codes, readBars(bits));
        merge(codes, readQr(inverted(bits)));
        if (!codes.empty()) return codes;
    }
    return codes;
}

}

std::vector<Code> readCodes(const Image& image) {
    if (image.width < 16 || image.height < 8) return {};
    auto codes = attempt(image);
    if (codes.empty() && std::uint64_t(image.width) * image.height < 2'000'000) codes = attempt(doubled(image));
    if (codes.empty() && image.width >= 600 && image.height >= 300) {
        auto smaller = halved(image);
        codes = attempt(smaller);
        if (codes.empty() && smaller.width >= 600) codes = attempt(halved(smaller));
    }
    return codes;
}

}
