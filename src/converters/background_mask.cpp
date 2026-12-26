#include "background_parts.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace mt::converters::background {
namespace {

constexpr int side = backgroundSide;

struct Coordinate {
    int left, right;
    float fraction;

    Coordinate(int pixel, int extent) {
        const auto at = std::clamp((pixel + 0.5) * side / extent - 0.5, 0.0, double(side - 1));
        left = static_cast<int>(at);
        right = std::min(left + 1, side - 1);
        fraction = static_cast<float>(at - left);
    }
};

struct View {
    Image& image;
    bool transposed;
    int width, height;
    std::span<const float> mask;
    std::vector<Coordinate> columns;

    View(Image& source, std::span<const float> values) : image(source), transposed(source.width / 2 > source.height),
        width(transposed ? source.height : source.width), height(transposed ? source.width : source.height), mask(values) {
        columns.reserve(width);
        for (int x = 0; x < width; ++x) columns.emplace_back(x, width);
    }

    BYTE* pixel(int x, int y) const {
        const auto index = transposed ? std::size_t(x) * image.width + y : std::size_t(y) * image.width + x;
        return image.bgra.data() + 4 * index;
    }

    float prior(int x, const Coordinate& row) const {
        const auto& column = columns[x];
        const auto at = [&](int a, int b) { return mask[transposed ? a * side + b : b * side + a]; };
        const auto top = std::lerp(at(column.left, row.left), at(column.right, row.left), column.fraction);
        const auto bottom = std::lerp(at(column.left, row.right), at(column.right, row.right), column.fraction);
        return std::lerp(top, bottom, row.fraction);
    }
};

template<std::size_t N>
class Box {
public:
    using Cell = std::array<float, N>;

    Box(const View& view, int radius) : width_(view.width), height_(view.height), radius_(radius),
        rows_(std::min(2 * radius + 1, height_)), ring_(std::size_t(rows_) * width_),
        columns_(width_), result_(width_) {}

    template<class Row>
    const std::vector<Cell>& advance(int y, Row input) {
        while (top_ < y - radius_) update(top_++, -1);
        while (bottom_ < height_ && bottom_ <= y + radius_) {
            const int row = bottom_++;
            input(row, std::span<Cell>(ring_.data() + offset(row), width_));
            update(row, 1);
        }
        std::array<double, N> sum{};
        int right = 0, left = 0;
        for (int x = 0; x < width_; ++x) {
            if (left < x - radius_) {
                for (std::size_t c = 0; c < N; ++c) sum[c] -= columns_[left][c];
                ++left;
            }
            while (right < width_ && right <= x + radius_) {
                for (std::size_t c = 0; c < N; ++c) sum[c] += columns_[right][c];
                ++right;
            }
            const auto inverse = 1.0 / (double(bottom_ - top_) * (right - left));
            for (std::size_t c = 0; c < N; ++c) result_[x][c] = static_cast<float>(sum[c] * inverse);
        }
        return result_;
    }

private:
    std::size_t offset(int row) const { return std::size_t(row % rows_) * width_; }

    void update(int row, float sign) {
        const auto* data = ring_.data() + offset(row);
        for (int x = 0; x < width_; ++x) {
            for (std::size_t c = 0; c < N; ++c) columns_[x][c] += sign * data[x][c];
        }
    }

    int width_, height_, radius_, rows_, top_ = 0, bottom_ = 0;
    std::vector<Cell> ring_;
    std::vector<std::array<double, N>> columns_;
    std::vector<Cell> result_;
};

float guide(const BYTE* pixel) {
    const float luma = (0.0722f * pixel[0] + 0.7152f * pixel[1] + 0.2126f * pixel[2]) / 255.0f;
    return std::lerp(0.5f, luma, pixel[3] / 255.0f);
}

BYTE byte(float value) {
    return static_cast<BYTE>(std::clamp(value, 0.0f, 255.0f) + 0.5f);
}

void finishPixel(BYTE* pixel, const Box<6>::Cell& coefficients, float mask, float alpha, std::string_view fill) {
    const float weight = coefficients[2];
    for (int c = 0; c < 3; ++c) {
        float foreground = pixel[c];
        if (pixel[3] == 255 && mask > 0 && mask < 1 && weight > 0.001f) {
            const float old = coefficients[3 + c] / weight;
            const float recovered = (foreground - (1 - mask) * old) / std::max(mask, 0.08f);
            foreground = std::lerp(foreground, std::clamp(recovered, 0.0f, 255.0f), std::min(1.0f, mask / 0.12f));
        }
        pixel[c] = fill == "none" ? (alpha > 0 ? byte(foreground) : BYTE{0})
            : byte(std::lerp(fill == "white" ? 255.0f : 0.0f, foreground, alpha));
    }
    pixel[3] = fill == "none" ? byte(255 * alpha) : BYTE{255};
}

}

bool refine(Image& image, std::span<const float> mask, std::string_view fill, std::stop_token stop) {
    const View view(image, mask);
    const int radius = std::max(1, std::max(view.width, view.height) / 100);
    Box<4> moments(view, radius);
    Box<6> coefficients(view, radius);
    const auto source = [&](int row, std::span<Box<4>::Cell> cells) {
        stopIfAsked(stop);
        const Coordinate y(row, view.height);
        for (int x = 0; x < view.width; ++x) {
            const auto value = guide(view.pixel(x, row)), prior = view.prior(x, y);
            cells[x] = {value, prior, value * value, value * prior};
        }
    };
    const auto fit = [&](int row, std::span<Box<6>::Cell> cells) {
        const auto& local = moments.advance(row, source);
        const Coordinate y(row, view.height);
        for (int x = 0; x < view.width; ++x) {
            const auto [mean, prior, square, product] = local[x];
            const auto slope = (product - mean * prior) / (std::max(0.0f, square - mean * mean) + 0.0004f);
            const auto* pixel = view.pixel(x, row);
            const float weight = pixel[3] == 255 ? std::max(0.0f, 1 - 12.5f * view.prior(x, y)) : 0;
            cells[x] = {slope, prior - slope * mean, weight, weight * pixel[0], weight * pixel[1], weight * pixel[2]};
        }
    };
    double total = 0;
    for (int y = 0; y < view.height; ++y) {
        stopIfAsked(stop);
        const auto& row = coefficients.advance(y, fit);
        for (int x = 0; x < view.width; ++x) {
            auto* pixel = view.pixel(x, y);
            const float filtered = row[x][0] * guide(pixel) + row[x][1];
            const float opacity = std::clamp((filtered - 0.018f) / 0.972f, 0.0f, 1.0f);
            const float alpha = opacity * (pixel[3] / 255.0f);
            total += alpha;
            finishPixel(pixel, row[x], opacity, alpha, fill);
        }
    }
    return total >= std::max(0.1, 0.0005 * view.width * view.height);
}

}
