#pragma once

#include "docx_text.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <initializer_list>

namespace mt::documents::docx_text_detail {

inline constexpr std::size_t maxNodes = 250000;
inline constexpr std::size_t maxDepth = 64;
inline constexpr std::size_t maxColumns = 63;
inline constexpr std::size_t maxPictures = 4096;
inline constexpr std::size_t maxPartBytes = std::size_t{64} << 20;

inline void checkStop(std::stop_token stop) {
    if (stop.stop_requested()) throw Error{std::string(formats::cancelledKey), {}};
}

template<class T>
T take(Result<T> result) {
    if (!result) throw result.error();
    return std::move(*result);
}

inline void check(formats::Status status) {
    if (!status) throw status.error();
}

inline void limit(std::string_view detail) {
    throw Error{"error.documents.structure_limit", std::string(detail)};
}

inline bool oneOf(std::string_view value, std::initializer_list<std::string_view> choices) {
    return std::ranges::find(choices, value) != choices.end();
}

inline std::string asciiLower(std::string_view value) {
    std::string result(value);
    for (auto& c : result) if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + ('a' - 'A'));
    return result;
}

inline bool space(char c) { return c == ' ' || c == '\r' || c == '\n' || c == '\t' || c == '\f'; }

inline std::string_view trim(std::string_view value) {
    while (!value.empty() && space(value.front())) value.remove_prefix(1);
    while (!value.empty() && space(value.back())) value.remove_suffix(1);
    return value;
}

template<class T>
std::optional<T> decimal(std::string_view value) {
    if (value.starts_with('+')) value.remove_prefix(1);
    if (value.empty()) return {};
    T result{};
    const auto end = value.data() + value.size();
    const auto parsed = std::from_chars(value.data(), end, result);
    if (parsed.ptr != end || parsed.ec != std::errc{}) return {};
    if constexpr (std::is_floating_point_v<T>) if (!std::isfinite(result)) return {};
    return result;
}

inline bool safeLink(std::string_view address) {
    if (address.size() > 4096 || std::ranges::any_of(address, [](unsigned char c) { return c < 32 || c == 127; })) return false;
    const auto scheme = asciiLower(address.substr(0, 8));
    return scheme.starts_with("http://") || scheme.starts_with("https://") || scheme.starts_with("mailto:") ||
        scheme.starts_with("tel:") || (address.starts_with('#') && address.size() > 1);
}

}
