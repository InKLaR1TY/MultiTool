#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

namespace mt::fonts {

enum class Format { ttf, otf, woff };

struct Options {
    std::uint32_t face = 0;
    std::stop_token stop;
    std::function<void(std::uint64_t done, std::uint64_t total)> progress;
};

struct Notice {
    std::string_view key;
    std::uint16_t bits = 0;
};

struct Status {
    std::string_view errorKey;
    std::vector<Notice> notices;
    explicit operator bool() const noexcept { return errorKey.empty(); }
};

struct Names {
    std::string family;
    std::string subfamily;
    std::string full;
};

struct Info {
    Format outlines = Format::ttf;
    std::uint32_t faceCount = 0;
    Names en;
    Names ru;
    std::uint16_t glyphCount = 0;
    std::uint16_t russianLetters = 0;
    std::uint16_t cyrillicCodepoints = 0;
    std::optional<std::uint16_t> embeddingBits;
};

struct Inspection {
    Info info;
    Status status;
};

struct Output {
    std::filesystem::path path;
    Status status;
};

Inspection inspect(const std::filesystem::path& input, const Options& options = {}) noexcept;
Output convert(const std::filesystem::path& input, const std::filesystem::path& output, Format target,
    const Options& options = {}) noexcept;
Output preview(const std::filesystem::path& input, const std::filesystem::path& output,
    std::string_view language, const Options& options = {}) noexcept;

}
