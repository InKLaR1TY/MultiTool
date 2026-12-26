#pragma once

#include "image.h"

namespace mt::screen {

struct Code {
    std::string kind, text;
    bool operator==(const Code&) const = default;
};

std::vector<Code> readCodes(const Image& image);

struct Bits {
    int width = 0, height = 0;
    std::vector<std::uint8_t> dark;
    bool at(int x, int y) const { return x >= 0 && y >= 0 && x < width && y < height && dark[static_cast<std::size_t>(y) * width + x]; }
};

std::vector<Code> readQr(const Bits& bits);
std::vector<Code> readBars(const Bits& bits);
std::optional<std::string> decodeQrGrid(const Bits& grid);

}
