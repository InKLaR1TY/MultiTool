#pragma once

#include "odt_rtf.h"
#include "formats/detail.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <format>
#include <limits>
#include <string_view>

namespace mt::documents::office_formats {

constexpr std::size_t maxDepth = 64;
constexpr std::size_t maxNodes = 500000;
constexpr std::size_t maxColumns = 512;
constexpr std::size_t maxPictures = 4096;
constexpr std::uint64_t maxContent = std::uint64_t{128} << 20;
constexpr std::uint64_t maxArchive = std::uint64_t{2} << 30;

struct Failure { Error error; };

[[noreturn]] inline void fail(std::string key, std::string detail = {}) {
    throw Failure{{std::move(key), std::move(detail)}};
}

inline void stop(std::stop_token token) {
    if (token.stop_requested()) fail(std::string(formats::cancelledKey));
}

inline void limit(bool exceeded) {
    if (exceeded) fail("error.documents.odt_rtf_limit");
}

template<class Value>
Value take(Result<Value> result, std::string_view key = {}) {
    if (!result) {
        if (key.empty() || result.cancelled()) throw Failure{result.error()};
        fail(std::string(key), result.error().key);
    }
    return std::move(*result);
}

inline void require(formats::Status status, std::string_view key = {}) {
    if (!status) {
        if (key.empty() || status.cancelled()) throw Failure{status.error()};
        fail(std::string(key), status.error().key);
    }
}

inline int integer(std::string_view value, int fallback = 0) {
    int number{};
    const auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), number);
    return error == std::errc{} && end == value.data() + value.size() ? number : fallback;
}

inline std::optional<double> decimal(std::string_view value, std::string_view suffix) {
    if (!value.ends_with(suffix)) return {};
    value.remove_suffix(suffix.size());
    double number{};
    const auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), number);
    if (error != std::errc{} || end != value.data() + value.size() || !std::isfinite(number)) return {};
    return std::clamp(number, -100000.0, 100000.0);
}

inline double bounded(double value) {
    return std::isfinite(value) ? std::clamp(value, -100000.0, 100000.0) : 0;
}

inline bool safeLink(std::string_view value) {
    if (value.size() > 8192 || std::ranges::any_of(value, [](unsigned char ch) { return ch <= 0x20 || ch == 0x7f; })) return false;
    std::string prefix(value.substr(0, 8));
    for (auto& ch : prefix) {
        if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
    }
    return prefix.starts_with('#') || prefix.starts_with("http://") || prefix.starts_with("https://") ||
        prefix.starts_with("mailto:") || prefix.starts_with("tel:");
}

inline std::string utf8(char32_t code) {
    std::string result;
    formats::detail::appendUtf8(result, code);
    return result;
}

inline std::string counter(int number, std::string_view format) {
    if (format == "a" || format == "A") {
        std::string result;
        for (int n = std::max(number, 1); n > 0; n = (n - 1) / 26)
            result += static_cast<char>((format == "a" ? 'a' : 'A') + (n - 1) % 26);
        std::ranges::reverse(result);
        return result;
    }
    if ((format == "i" || format == "I") && number > 0 && number < 4000) {
        constexpr std::pair<int, std::string_view> numerals[]{{1000,"M"},{900,"CM"},{500,"D"},{400,"CD"},
            {100,"C"},{90,"XC"},{50,"L"},{40,"XL"},{10,"X"},{9,"IX"},{5,"V"},{4,"IV"},{1,"I"}};
        std::string result;
        for (const auto& [value, letters] : numerals) {
            for (; number >= value; number -= value) result += letters;
        }
        if (format == "i") for (auto& letter : result) letter = static_cast<char>(letter - 'A' + 'a');
        return result;
    }
    return std::to_string(number);
}

inline std::string imageExtension(std::string_view type) {
    if (type == "image/jpeg") return "jpg";
    if (type == "image/svg+xml") return "svg";
    if (type == "image/png" || type == "image/gif" || type == "image/bmp" || type == "image/webp" ||
        type == "image/tiff" || type == "image/wmf" || type == "image/emf") return std::string(type.substr(6));
    return {};
}

inline void lost(Converted& result, std::string key) {
    Notice notice{std::move(key), {}};
    if (std::ranges::find(result.notices, notice) == result.notices.end()) result.notices.push_back(std::move(notice));
}

struct GridSlot {
    const Cell* cell = nullptr;
    std::size_t start = 0;
    bool continued = false;
};

class TableGrid {
public:
    std::vector<GridSlot> row(const Row& source) {
        std::vector<GridSlot> slots(active_.size());
        for (std::size_t column = 0; column < active_.size(); ++column) {
            auto& merge = active_[column];
            if (merge.remaining > 0) {
                slots[column] = {merge.cell, merge.start, true};
                --merge.remaining;
            }
        }
        std::size_t column = 0;
        for (const auto& cell : source.cells) {
            const auto span = static_cast<std::size_t>(std::max(1, cell.columns));
            limit(span > maxColumns || cell.rows > static_cast<int>(maxNodes));
            for (;;) {
                limit(column + span > maxColumns);
                const auto end = std::min(column + span, slots.size());
                auto used = column;
                while (used < end && !slots[used].cell) ++used;
                if (used == end) break;
                column = used + 1;
            }
            if (column + span > slots.size()) slots.resize(column + span);
            if (slots.size() > active_.size()) active_.resize(slots.size());
            for (std::size_t at = column; at < column + span; ++at) {
                slots[at] = {&cell, column, false};
                active_[at] = {&cell, column, std::max(1, cell.rows) - 1};
            }
            column += span;
        }
        while (!slots.empty() && !slots.back().cell) slots.pop_back();
        return slots;
    }

private:
    struct Merge { const Cell* cell = nullptr; std::size_t start = 0; int remaining = 0; };
    std::vector<Merge> active_;
};

}
