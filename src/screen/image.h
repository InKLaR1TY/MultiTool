#pragma once

#include <windows.h>

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace mt::screen {

struct Image {
    int width = 0, height = 0;
    std::vector<std::uint32_t> pixels;

    Image() = default;
    Image(int w, int h, std::uint32_t color = 0xFF000000);
    bool empty() const { return pixels.empty(); }
    std::uint32_t at(int x, int y) const { return pixels[static_cast<std::size_t>(y) * width + x]; }
    std::uint32_t& at(int x, int y) { return pixels[static_cast<std::size_t>(y) * width + x]; }
};

RECT clip(RECT area, const Image& image);
Image crop(const Image& image, RECT area);
void pixelate(Image& image, RECT area, int block);
Image doubled(const Image& image);
std::vector<std::byte> encode(const Image& image, std::string_view format, std::string* error = nullptr);
std::optional<Image> decode(const std::vector<std::byte>& bytes);
std::optional<Image> load(const std::filesystem::path& file);
bool save(const Image& image, const std::filesystem::path& file, std::string* error = nullptr);
std::filesystem::path freeName(const std::filesystem::path& folder, std::wstring_view stem, std::wstring_view extension);
bool copyToClipboard(HWND owner, const Image& image);

}
