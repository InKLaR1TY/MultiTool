#pragma once

#include "background.h"

#include <wincodec.h>
#include <wrl/client.h>

namespace mt::converters::background {

using Microsoft::WRL::ComPtr;
using Path = std::filesystem::path;

inline constexpr std::uint64_t maxPixels = 50'000'000;

struct Failure {
    std::string_view key;
    std::string detail{};
};

inline void stopIfAsked(std::stop_token stop) {
    if (stop.stop_requested()) throw Failure{""};
}

struct Image {
    int width = 0, height = 0;
    double dpiX = 96, dpiY = 96;
    ComPtr<IWICColorContext> profile;
    std::vector<BYTE> bgra;
};

Image read(IWICImagingFactory* factory, const Path& input, std::stop_token stop);
void write(IWICImagingFactory* factory, const Path& path, const Image& image, std::stop_token stop);
std::vector<float> modelInput(const Image& image, std::stop_token stop);
bool refine(Image& image, std::span<const float> mask, std::string_view fill, std::stop_token stop);

}
