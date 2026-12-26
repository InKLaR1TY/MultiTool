#pragma once

#include "guess.h"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>

namespace mt {

class LayoutWords {
public:
    explicit LayoutWords(const std::filesystem::path& file);
    ~LayoutWords();
    LayoutWords(const LayoutWords&) = delete;
    LayoutWords& operator=(const LayoutWords&) = delete;

    static const LayoutWords& shared();
    bool loaded() const { return view_ != nullptr; }
    bool knows(std::wstring_view word, TypingLayout layout) const;
    std::optional<double> cost(std::wstring_view word, TypingLayout layout) const;

private:
    struct Language {
        std::uint32_t root = 0;
        std::span<const std::uint32_t> edges;
        const unsigned char* triples = nullptr;
    };

    const Language& language(TypingLayout layout) const { return languages_[layout == TypingLayout::Russian ? 0 : 1]; }

    const void* view_ = nullptr;
    std::array<Language, 2> languages_;
};

}
