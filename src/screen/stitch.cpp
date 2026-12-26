#include "stitch.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <map>

namespace mt::screen {
namespace {

std::uint64_t rowHash(const Image& image, int y) {
    std::uint64_t hash = 1469598103934665603ull;
    const int margin = std::min(24, image.width / 10);
    for (int x = 0; x < image.width - margin; ++x) {
        hash ^= image.at(x, y) & 0xFFFFFF;
        hash *= 1099511628211ull;
    }
    return hash;
}

std::vector<std::uint64_t> hashes(const Image& image) {
    std::vector<std::uint64_t> rows(image.height);
    for (int y = 0; y < image.height; ++y) rows[y] = rowHash(image, y);
    return rows;
}

}

std::optional<Overlap> findShift(const Image& previous, const Image& next) {
    if (previous.width != next.width || previous.height != next.height || previous.empty()) return std::nullopt;
    const int height = previous.height;
    const auto before = hashes(previous), after = hashes(next);
    int header = 0, footer = 0;
    while (header < height && before[header] == after[header]) ++header;
    if (header == height) return Overlap{0, 0, 0};
    while (footer < height - header && before[height - 1 - footer] == after[height - 1 - footer]) ++footer;
    const int top = header, bottom = height - footer;
    std::map<std::uint64_t, int> uses;
    for (int y = top; y < bottom; ++y) ++uses[before[y]];
    int best = 0;
    double bestScore = 0;
    for (int shift = 1; shift < bottom - top; ++shift) {
        const int overlap = bottom - top - shift;
        int telling = 0, wrong = 0;
        const int allowed = overlap / 20;
        for (int y = top; y < bottom - shift && wrong <= allowed; ++y) {
            if (before[y + shift] != after[y]) ++wrong;
            else if (uses[before[y + shift]] <= 3) ++telling;
        }
        if (wrong > allowed || telling < 3) continue;
        const double quality = 1 - 20.0 * wrong / overlap;
        const double score = (telling + 0.001 * overlap) * quality * quality + 0.0001;
        if (score > bestScore) {
            bestScore = score;
            best = shift;
        }
    }
    if (!best) return std::nullopt;
    return Overlap{best, header, footer};
}

Stitcher::Step Stitcher::add(const Image& frame) {
    if (frame.empty()) return Step::Lost;
    if (last_.empty()) {
        width_ = frame.width;
        rows_ = frame.pixels;
        last_ = frame;
        return Step::Added;
    }
    const auto found = findShift(last_, frame);
    if (!found) return Step::Lost;
    if (!found->shift) return Step::Same;
    const int bottom = frame.height - found->footer;
    const auto keep = [&](int footer) { rows_.resize(rows_.size() - static_cast<std::size_t>(footer) * width_); };
    if (found->footer > footer_) keep(found->footer - footer_);
    else if (found->footer < footer_) {
        const auto first = last_.pixels.begin() + static_cast<std::ptrdiff_t>(last_.height - footer_) * width_;
        rows_.insert(rows_.end(), first, first + static_cast<std::ptrdiff_t>(footer_ - found->footer) * width_);
    }
    footer_ = found->footer;
    const auto first = frame.pixels.begin() + static_cast<std::ptrdiff_t>(bottom - found->shift) * width_;
    rows_.insert(rows_.end(), first, first + static_cast<std::ptrdiff_t>(found->shift) * width_);
    last_ = frame;
    return height() >= maxHeight_ ? Step::Full : Step::Added;
}

Image Stitcher::result() const {
    Image image;
    image.width = width_;
    image.pixels = rows_;
    if (footer_) {
        const auto first = last_.pixels.begin() + static_cast<std::ptrdiff_t>(last_.height - footer_) * width_;
        image.pixels.insert(image.pixels.end(), first, last_.pixels.end());
    }
    image.height = width_ ? static_cast<int>(image.pixels.size() / width_) : 0;
    return image;
}

}
