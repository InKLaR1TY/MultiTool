#pragma once

#include "image.h"

namespace mt::screen {

struct Overlap {
    int shift = 0;
    int header = 0, footer = 0;
};

std::optional<Overlap> findShift(const Image& previous, const Image& next);

class Stitcher {
public:
    explicit Stitcher(int maxHeight = 30000) : maxHeight_(maxHeight) {}
    enum class Step { Added, Same, Lost, Full };
    Step add(const Image& frame);
    Image result() const;
    int height() const { return static_cast<int>(rows_.size() / (width_ ? width_ : 1)) + footer_; }

private:
    int maxHeight_;
    int width_ = 0, footer_ = 0;
    std::vector<std::uint32_t> rows_;
    Image last_;
};

}
