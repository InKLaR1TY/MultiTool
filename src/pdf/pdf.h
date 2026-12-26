#pragma once

#include "ocr/ocr.h"

#include <chrono>
#include <filesystem>
#include <functional>
#include <span>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

namespace mt::pdf {

struct Engines {
    std::filesystem::path pdfium;
    std::filesystem::path qpdf;
};

struct Progress {
    std::string_view stageKey;
    double fraction = 0;
};

struct Control {
    std::stop_token stop;
    std::function<void(const Progress&)> progress;
    std::chrono::steady_clock::time_point deadline = std::chrono::steady_clock::time_point::max();
};

template<class Value>
struct [[nodiscard]] Result {
    Value value{};
    std::string_view errorKey;
    std::vector<std::string_view> notices;
    explicit operator bool() const noexcept { return errorKey.empty(); }
    bool cancelled() const noexcept { return errorKey == "error.pdf.cancelled"; }
};

using Files = Result<std::vector<std::filesystem::path>>;

struct Source {
    std::filesystem::path path;
    std::string_view password{};
};

struct Range {
    int first = 1;
    int last = 1;
};

struct PageSize {
    double width = 0;
    double height = 0;
};

struct Info {
    std::vector<PageSize> pages;
    bool encrypted = false;
    std::string title;
};

struct Bookmark {
    int page = 0;
    unsigned depth = 0;
    std::string title;
};

enum class ImageFormat { Png, Jpeg };

struct RenderOptions {
    std::span<const Range> pages;
    double dpi = 144;
    ImageFormat format = ImageFormat::Png;
    double jpegQuality = 0.9;
};

struct SplitOptions {
    enum class Mode { Ranges, Every, Bookmarks };
    Mode mode = Mode::Ranges;
    std::span<const Range> ranges;
    int every = 1;
    unsigned bookmarkDepth = 0;
};

struct PageEdit {
    int page = 1;
    int quarterTurns = 0;
};

struct Overlay {
    std::string_view text;
    std::filesystem::path font;
    std::span<const Range> pages;
    double fontSize = 24;
    unsigned rgb = 0x202020;
    unsigned opacity = 255;
    double span = 0;
};

struct Numbering {
    Overlay style;
    int firstNumber = 1;
    double bottomMargin = 18;
};

struct PictureOptions {
    enum class Size { Image, A4, Letter, Custom };
    Size size = Size::Image;
    PageSize custom;
    double dpi = 96;
    double margin = 0;
};

struct OcrPage {
    int page = 1;
    double imageWidth = 0;
    double imageHeight = 0;
    std::span<const ocr::Word> words;
};

Result<Info> info(const Engines& engines, const Source& source, const Control& control = {}) noexcept;
Result<std::vector<Bookmark>> bookmarks(const Engines& engines, const Source& source, const Control& control = {}) noexcept;
Result<std::string> extractText(const Engines& engines, const Source& source, std::span<const Range> pages = {},
    const Control& control = {}) noexcept;
Files render(const Engines& engines, const Source& source, const std::filesystem::path& outputDirectory,
    const RenderOptions& options = {}, const Control& control = {}) noexcept;
Files extractImages(const Engines& engines, const Source& source, const std::filesystem::path& outputDirectory,
    std::span<const Range> pages = {}, const Control& control = {}) noexcept;
Files merge(const Engines& engines, std::span<const std::filesystem::path> sources,
    const std::filesystem::path& output, const Control& control = {}) noexcept;
Files split(const Engines& engines, const std::filesystem::path& source, const std::filesystem::path& outputDirectory,
    const SplitOptions& options, const Control& control = {}) noexcept;
Files organize(const Engines& engines, const std::filesystem::path& source, const std::filesystem::path& output,
    std::span<const PageEdit> pages, const Control& control = {}) noexcept;
Files watermark(const Engines& engines, const std::filesystem::path& source, const std::filesystem::path& output,
    const Overlay& options, const Control& control = {}) noexcept;
Files numberPages(const Engines& engines, const std::filesystem::path& source, const std::filesystem::path& output,
    const Numbering& options, const Control& control = {}) noexcept;
Files protect(const Engines& engines, const std::filesystem::path& source, const std::filesystem::path& output,
    std::string_view userPassword, std::string_view ownerPassword, const Control& control = {}) noexcept;
Files unprotect(const Engines& engines, const Source& source, const std::filesystem::path& output,
    const Control& control = {}) noexcept;
Files compress(const Engines& engines, const std::filesystem::path& source, const std::filesystem::path& output,
    int jpegQuality = 75, const Control& control = {}) noexcept;
Files linearize(const Engines& engines, const std::filesystem::path& source, const std::filesystem::path& output,
    const Control& control = {}) noexcept;
Files repair(const Engines& engines, const std::filesystem::path& source, const std::filesystem::path& output,
    const Control& control = {}) noexcept;
Files picturesToPdf(const Engines& engines, std::span<const std::filesystem::path> pictures,
    const std::filesystem::path& output, const PictureOptions& options = {}, const Control& control = {}) noexcept;
Files addOcrLayer(const Engines& engines, const std::filesystem::path& source, const std::filesystem::path& output,
    std::span<const OcrPage> pages, const std::filesystem::path& font = {}, const Control& control = {}) noexcept;

}
