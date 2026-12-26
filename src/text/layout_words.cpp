#include "layout_words.h"
#include "shared/paths.h"

#include <windows.h>

namespace mt {
namespace {

constexpr std::uint32_t signature = 0x3157544D;
constexpr std::size_t headerWords = 5, alphabet = 34, tripleBytes = alphabet * alphabet * alphabet;
constexpr std::uint32_t outside = 33;

std::uint32_t letterIndex(wchar_t ch, TypingLayout layout) {
    if (layout == TypingLayout::Russian) {
        if (ch == L'ё') ch = L'е';
        return ch >= L'а' && ch <= L'я' ? static_cast<std::uint32_t>(ch - L'а') + 1 : outside;
    }
    if (ch == L'\'') return 27;
    return ch >= L'a' && ch <= L'z' ? static_cast<std::uint32_t>(ch - L'a') + 1 : outside;
}

struct Handle {
    HANDLE value;
    ~Handle() { if (value && value != INVALID_HANDLE_VALUE) CloseHandle(value); }
};

}

LayoutWords::LayoutWords(const std::filesystem::path& file) {
    const Handle source{CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr)};
    LARGE_INTEGER size{};
    if (source.value == INVALID_HANDLE_VALUE || !GetFileSizeEx(source.value, &size) ||
        size.QuadPart < static_cast<LONGLONG>(headerWords * sizeof(std::uint32_t)) || size.QuadPart > 64 * 1024 * 1024) return;
    const Handle mapping{CreateFileMappingW(source.value, nullptr, PAGE_READONLY, 0, 0, nullptr)};
    if (!mapping.value) return;
    const void* view = MapViewOfFile(mapping.value, FILE_MAP_READ, 0, 0, 0);
    if (!view) return;
    const auto* header = static_cast<const std::uint32_t*>(view);
    const auto expected = (headerWords + static_cast<std::uint64_t>(header[2]) + header[4]) * sizeof(std::uint32_t) + 2 * tripleBytes;
    if (header[0] != signature || expected != static_cast<std::uint64_t>(size.QuadPart) || header[1] >= header[2] || header[3] >= header[4]) {
        UnmapViewOfFile(view);
        return;
    }
    const auto* russian = header + headerWords;
    const auto* english = russian + header[2];
    const auto* triples = reinterpret_cast<const unsigned char*>(english + header[4]);
    languages_[0] = {header[1], {russian, header[2]}, triples};
    languages_[1] = {header[3], {english, header[4]}, triples + tripleBytes};
    view_ = view;
}

LayoutWords::~LayoutWords() { if (view_) UnmapViewOfFile(view_); }

const LayoutWords& LayoutWords::shared() {
    static const LayoutWords words(assetsDir() / L"layout-words.bin");
    return words;
}

bool LayoutWords::knows(std::wstring_view word, TypingLayout layout) const {
    if (!view_ || word.empty()) return false;
    const auto& [root, edges, triples] = language(layout);
    std::size_t at = root;
    for (std::size_t i = 0; i < word.size(); ++i) {
        const auto wanted = letterIndex(word[i], layout);
        if (!at || wanted == outside) return false;
        while (at < edges.size() && (edges[at] & 63) != wanted) {
            if (edges[at] & 128) return false;
            ++at;
        }
        if (at >= edges.size()) return false;
        if (i + 1 == word.size()) return (edges[at] & 64) != 0;
        at = edges[at] >> 8;
    }
    return false;
}

std::optional<double> LayoutWords::cost(std::wstring_view word, TypingLayout layout) const {
    if (!view_ || word.empty()) return std::nullopt;
    const auto* triples = language(layout).triples;
    std::size_t first = 0, second = 0, total = 0;
    for (std::size_t i = 0; i <= word.size(); ++i) {
        const std::size_t third = i < word.size() ? letterIndex(word[i], layout) : 0;
        total += triples[(first * alphabet + second) * alphabet + third];
        first = second;
        second = third;
    }
    return static_cast<double>(total) / 16 / static_cast<double>(word.size() + 1);
}

}
