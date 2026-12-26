#pragma once

#include "ocr.h"

#include <cstdint>

namespace mt::ocr::detail {

inline constexpr int maxSide = 32768;
inline constexpr std::size_t maxEncoded = 32 * 1024 * 1024;
inline constexpr std::size_t maxPixels = 24'000'000;
inline constexpr std::size_t maxScaledPixels = 96'000'000;
inline constexpr std::size_t maxTiles = 192;
inline constexpr std::size_t maxWords = 100'000;
inline constexpr std::size_t maxWordBytes = 1024;
inline constexpr std::size_t maxTextBytes = 8 * 1024 * 1024;

struct Issue {
    std::string_view key;
};

template<typename Value>
Value failure(std::string_view key) noexcept {
    Value value;
    value.errorKey = key;
    return value;
}

inline void check(const Control& control) {
    if (control.stop.stop_requested()) throw Issue{"error.ocr.cancelled"};
    if (std::chrono::steady_clock::now() >= control.deadline) throw Issue{"error.ocr.deadline"};
}

inline double right(const Box& box) { return box.x + box.width; }
inline double bottom(const Box& box) { return box.y + box.height; }

Box unite(const Box& first, const Box& second);
char32_t nextCodePoint(std::string_view& text);
bool isCyrillic(char32_t point);
bool isLatin(char32_t point);

struct Image {
    int width = 0;
    int height = 0;
    std::vector<std::uint8_t> pixels;
};

struct Tile {
    int x;
    int y;
    int width;
    int height;
    Box core;
};

struct Detection {
    Word word;
    std::size_t pass;
    Language language;
    bool clipped;
    bool central;
};

Image decode(std::span<std::byte> encoded, const Control& control);
std::vector<Tile> planTiles(int width, int height, int limit);
Box projectBox(const Box& box, const Tile& tile, int scale, double sine, double cosine);
void sample(const Image& image, const Tile& tile, int scale, std::span<std::uint8_t> output,
    std::size_t stride, const Control& control);
std::vector<Word> mergeDetections(std::vector<Detection> detections, int width, int height, int scale,
    const Control& control);
Result arrange(std::vector<Word> words, const Control& control);

}
