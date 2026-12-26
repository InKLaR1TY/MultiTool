#pragma once

#include <chrono>
#include <cstddef>
#include <span>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

namespace mt::ocr {

enum class Language { English, Russian, Mixed };

struct Control {
    std::stop_token stop;
    std::chrono::steady_clock::time_point deadline = std::chrono::steady_clock::time_point::max();
};

struct Options {
    Language language = Language::English;
    unsigned scale = 0;
    Control control;
};

struct Box {
    double x = 0;
    double y = 0;
    double width = 0;
    double height = 0;
};

struct Word {
    std::string text;
    Box box;
};

struct Line {
    Box box;
    std::size_t firstWord = 0;
    std::size_t wordCount = 0;
};

struct Paragraph {
    Box box;
    std::size_t firstLine = 0;
    std::size_t lineCount = 0;
};

struct Column {
    Box box;
    std::size_t firstParagraph = 0;
    std::size_t paragraphCount = 0;
};

struct Result {
    std::string_view errorKey;
    std::string text;
    std::vector<Word> words;
    std::vector<Line> lines;
    std::vector<Paragraph> paragraphs;
    std::vector<Column> columns;
};

struct Languages {
    std::string_view errorKey;
    std::vector<std::string> tags;
};

Languages installedLanguages(const Control& control = {}) noexcept;
Language readableLanguage() noexcept;
Result recognize(std::span<const std::byte> encodedImage, const Options& options = {}) noexcept;
Result layout(std::span<const Word> words, const Control& control = {}) noexcept;

}
