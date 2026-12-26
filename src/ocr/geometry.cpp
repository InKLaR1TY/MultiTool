#include "detail.h"

#include <algorithm>
#include <cmath>
#include <numeric>

namespace mt::ocr::detail {
namespace {

struct AxisTile {
    int start;
    int end;
    double coreStart;
    double coreEnd;
};

std::vector<AxisTile> tileAxis(int size, int limit) {
    if (size <= limit) return {{0, size, 0, static_cast<double>(size)}};
    const int stride = limit - std::min(192, limit / 4);
    const int span = size - limit;
    const int count = 1 + (span + stride - 1) / stride;
    if (count > static_cast<int>(maxTiles)) throw Issue{"error.ocr.image_limit"};
    std::vector<AxisTile> tiles;
    tiles.reserve(count);
    for (int i = 0; i < count; ++i) {
        const int start = span * i / (count - 1);
        const double split = tiles.empty() ? 0 : (tiles.back().end + start) / 2.0;
        if (!tiles.empty()) tiles.back().coreEnd = split;
        tiles.push_back({start, start + limit, split, static_cast<double>(size)});
    }
    return tiles;
}

int priority(const Detection& detection) {
    std::string_view remaining = detection.word.text;
    int cyrillic = 0;
    int latin = 0;
    while (!remaining.empty()) {
        const auto point = nextCodePoint(remaining);
        cyrillic += isCyrillic(point);
        latin += isLatin(point);
    }
    int language = 0;
    if (cyrillic > latin && detection.language == Language::Russian) language = 3;
    if (latin > cyrillic && detection.language == Language::English) language = 2;
    if (cyrillic == 0 && latin == 0 && detection.language == Language::English) language = 1;
    return 8 * !detection.clipped + 2 * language + detection.central;
}

bool sameLocation(const Box& first, const Box& second) {
    const double width = std::min(right(first), right(second)) - std::max(first.x, second.x);
    const double height = std::min(bottom(first), bottom(second)) - std::max(first.y, second.y);
    return width > 0.5 * std::min(first.width, second.width) &&
        height > 0.65 * std::min(first.height, second.height);
}

class DetectionGrid {
public:
    DetectionGrid(int width, int height, int scale)
        : scale_(scale), columns_(1 + width * scale / cellSize),
          cells_(static_cast<std::size_t>(columns_) * (1 + height * scale / cellSize)) {}

    bool insert(std::size_t index, const std::vector<Detection>& detections) {
        const auto& candidate = detections[index];
        const int left = cell(candidate.word.box.x);
        const int top = cell(candidate.word.box.y);
        const int endX = cell(right(candidate.word.box));
        const int endY = cell(bottom(candidate.word.box));
        for (int y = top; y <= endY; ++y) {
            for (int x = left; x <= endX; ++x) {
                const auto& entries = at(x, y);
                spend(entries.size() + 1);
                for (const auto previous : entries) {
                    const auto& accepted = detections[previous];
                    if (accepted.pass != candidate.pass && sameLocation(accepted.word.box, candidate.word.box))
                        return false;
                }
            }
        }
        for (int y = top; y <= endY; ++y) {
            for (int x = left; x <= endX; ++x) at(x, y).push_back(index);
        }
        return true;
    }

private:
    static constexpr int cellSize = 64;

    int cell(double coordinate) const { return static_cast<int>(coordinate * scale_) / cellSize; }

    std::vector<std::size_t>& at(int x, int y) {
        return cells_[static_cast<std::size_t>(y) * columns_ + x];
    }

    void spend(std::size_t amount) {
        if (amount > remaining_) throw Issue{"error.ocr.result_limit"};
        remaining_ -= amount;
    }

    int scale_;
    int columns_;
    std::vector<std::vector<std::size_t>> cells_;
    std::size_t remaining_ = 4'000'000;
};

}

Box unite(const Box& first, const Box& second) {
    const auto x = std::min(first.x, second.x);
    const auto y = std::min(first.y, second.y);
    return {x, y, std::max(right(first), right(second)) - x, std::max(bottom(first), bottom(second)) - y};
}

char32_t nextCodePoint(std::string_view& text) {
    const auto lead = static_cast<unsigned char>(text.front());
    text.remove_prefix(1);
    if (lead < 0x80) return lead;
    if (lead < 0xc2 || lead > 0xf4) throw Issue{"error.ocr.invalid_word"};
    const int count = lead < 0xe0 ? 1 : lead < 0xf0 ? 2 : 3;
    const char32_t minimum = count == 1 ? 0x80 : count == 2 ? 0x800 : 0x10000;
    char32_t point = lead & (0x7f >> (count + 1));
    for (int i = 0; i < count; ++i) {
        if (text.empty()) throw Issue{"error.ocr.invalid_word"};
        const auto byte = static_cast<unsigned char>(text.front());
        if ((byte & 0xc0) != 0x80) throw Issue{"error.ocr.invalid_word"};
        point = (point << 6) | (byte & 0x3f);
        text.remove_prefix(1);
    }
    if (point < minimum || point > 0x10ffff || (point >= 0xd800 && point <= 0xdfff))
        throw Issue{"error.ocr.invalid_word"};
    return point;
}

bool isCyrillic(char32_t point) {
    return (point >= U'А' && point <= U'я') || point == U'Ё' || point == U'ё';
}

bool isLatin(char32_t point) {
    return (point >= U'A' && point <= U'Z') || (point >= U'a' && point <= U'z');
}

std::vector<Tile> planTiles(int width, int height, int limit) {
    if (limit <= 0) throw Issue{"error.ocr.engine_unavailable"};
    const auto xs = tileAxis(width, limit);
    const auto ys = tileAxis(height, limit);
    if (xs.size() * ys.size() > maxTiles) throw Issue{"error.ocr.image_limit"};
    std::vector<Tile> tiles;
    tiles.reserve(xs.size() * ys.size());
    for (const auto& y : ys) {
        for (const auto& x : xs) {
            tiles.push_back({x.start, y.start, x.end - x.start, y.end - y.start,
                {x.coreStart, y.coreStart, x.coreEnd - x.coreStart, y.coreEnd - y.coreStart}});
        }
    }
    return tiles;
}

Box projectBox(const Box& box, const Tile& tile, int scale, double sine, double cosine) {
    const double halfWidth = tile.width / 2.0;
    const double halfHeight = tile.height / 2.0;
    const double x = box.x + box.width / 2 - halfWidth;
    const double y = box.y + box.height / 2 - halfHeight;
    const double centerX = halfWidth + x * cosine - y * sine;
    const double centerY = halfHeight + x * sine + y * cosine;
    const double radiusX = (box.width * std::abs(cosine) + box.height * std::abs(sine)) / 2;
    const double radiusY = (box.width * std::abs(sine) + box.height * std::abs(cosine)) / 2;
    const auto left = std::clamp(centerX - radiusX, 0.0, static_cast<double>(tile.width));
    const auto top = std::clamp(centerY - radiusY, 0.0, static_cast<double>(tile.height));
    const auto endX = std::clamp(centerX + radiusX, 0.0, static_cast<double>(tile.width));
    const auto endY = std::clamp(centerY + radiusY, 0.0, static_cast<double>(tile.height));
    return {(tile.x + left) / scale, (tile.y + top) / scale, (endX - left) / scale, (endY - top) / scale};
}

std::vector<Word> mergeDetections(std::vector<Detection> detections, int width, int height, int scale,
    const Control& control) {
    check(control);
    std::vector<int> scores;
    scores.reserve(detections.size());
    for (const auto& detection : detections) {
        if (scores.size() % 256 == 0) check(control);
        scores.push_back(priority(detection));
    }
    std::vector<std::size_t> order(detections.size());
    std::iota(order.begin(), order.end(), std::size_t{0});
    std::stable_sort(order.begin(), order.end(), [&](auto a, auto b) { return scores[a] > scores[b]; });
    DetectionGrid grid(width, height, scale);
    std::vector<std::size_t> accepted;
    for (const auto index : order) {
        check(control);
        if (grid.insert(index, detections)) accepted.push_back(index);
        if (accepted.size() > maxWords) throw Issue{"error.ocr.result_limit"};
    }
    std::vector<Word> words;
    words.reserve(accepted.size());
    std::size_t bytes = 0;
    for (const auto index : accepted) {
        if (words.size() % 256 == 0) check(control);
        auto& word = detections[index].word;
        bytes += word.text.size();
        if (bytes > maxTextBytes) throw Issue{"error.ocr.result_limit"};
        words.push_back(std::move(word));
    }
    return words;
}

}
