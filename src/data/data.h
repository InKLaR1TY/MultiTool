#pragma once

#include <cstddef>
#include <cstdint>
#include <stop_token>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace mt::data {

inline constexpr std::size_t maxBytes = std::size_t{512} * 1024 * 1024;
inline constexpr std::size_t maxItems = 20000000;
inline constexpr std::size_t maxDepth = 64;
inline constexpr std::int64_t maxSubtitleTime = 359999999;

struct Notice {
    std::string_view key;
    std::string detail;
};

template<class T>
struct Result {
    T value{};
    std::string_view errorKey;
    std::vector<Notice> notices;

    explicit operator bool() const noexcept { return errorKey.empty(); }
};

struct Number {
    enum class Syntax { Decimal, Yaml, Toml };

    std::string text;
    Syntax syntax = Syntax::Decimal;

    bool operator==(const Number&) const = default;
};

struct DateTime {
    std::string text;
    bool operator==(const DateTime&) const = default;
};

struct Value {
    using Array = std::vector<Value>;
    using Object = std::vector<std::pair<std::string, Value>>;
    using Storage = std::variant<std::nullptr_t, bool, Number, std::string, DateTime, Array, Object>;

    Storage data{};

    bool operator==(const Value&) const = default;
};

enum class Format { Json, Yaml, Toml, Ini, Xml };

Result<Value> readValue(Format format, std::string_view input, std::stop_token stop = {}) noexcept;
Result<std::string> writeValue(Format format, const Value& value, std::stop_token stop = {}) noexcept;
Result<std::string> convertValue(Format source, Format target, std::string_view input,
                                 std::stop_token stop = {}) noexcept;

using Row = std::vector<std::string>;
using Table = std::vector<Row>;

enum class TableFormat { Csv, Tsv };
enum class TableAxis { Rows, Columns };

struct Dialect {
    char delimiter = '\0';
    char quote = '\0';
};

struct DelimitedTable {
    Table rows;
    Dialect dialect;
};

Result<DelimitedTable> readTable(TableFormat format, std::string_view input, Dialect dialect = {},
                                 std::stop_token stop = {}) noexcept;
Result<std::string> writeTable(TableFormat format, const Table& table, Dialect dialect = {},
                                 std::stop_token stop = {}) noexcept;
Result<Table> objectsToTable(const Value& objects, std::stop_token stop = {}) noexcept;
Result<Value> tableToObjects(const Table& table, std::stop_token stop = {}) noexcept;
Result<std::pair<Table, Table>> splitTable(const Table& table, TableAxis axis, std::size_t index,
                                           std::stop_token stop = {}) noexcept;
Result<Table> mergeTables(const Table& first, const Table& second, TableAxis axis,
                          std::stop_token stop = {}) noexcept;

enum class SubtitleFormat { Srt, Vtt, Ass, Sbv };

struct Cue {
    std::int64_t startMs = 0;
    std::int64_t endMs = 0;
    std::string text;
    std::string id;
    std::string settings;
    std::string sourceAssText;
};

struct Subtitles {
    SubtitleFormat source = SubtitleFormat::Srt;
    std::vector<Cue> cues;
    std::string preamble;
};

Result<Subtitles> readSubtitles(SubtitleFormat format, std::string_view input,
                              std::stop_token stop = {}) noexcept;
Result<std::string> writeSubtitles(SubtitleFormat format, const Subtitles& subtitles,
                                  std::stop_token stop = {}) noexcept;
Result<Subtitles> shiftSubtitles(const Subtitles& subtitles, std::int64_t offsetMs,
                               std::stop_token stop = {}) noexcept;
Result<Subtitles> stretchSubtitles(const Subtitles& subtitles, double factor, std::int64_t anchorMs = 0,
                                 std::stop_token stop = {}) noexcept;

}
