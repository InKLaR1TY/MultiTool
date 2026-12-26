#pragma once

#include "data/data.h"
#include "documents/document.h"

#include <filesystem>
#include <functional>
#include <optional>

namespace mt::sheets {

inline constexpr std::size_t maxRows = 1048576;
inline constexpr std::size_t maxColumns = 16384;
inline constexpr std::size_t maxSheets = 4096;
inline constexpr std::size_t maxCells = 20000000;
inline constexpr std::size_t maxTextBytes = std::size_t{768} << 20;

enum class Format { Xlsx, Xlsm, Ods, Html };
enum class Visibility { Visible, Hidden, VeryHidden };

struct Address {
    std::size_t row = 0;
    std::size_t column = 0;
    auto operator<=>(const Address&) const = default;
};

struct Merge {
    Address first, last;
    bool operator==(const Merge&) const = default;
};

struct Sheet {
    std::string name;
    data::Table rows;
    std::vector<Merge> merges;
    Visibility visibility = Visibility::Visible;
    std::size_t headerRows = 1;
    bool inferNumbers = true;
    std::vector<Address> numbers;
};

using Workbook = std::vector<Sheet>;

struct Progress {
    std::string_view stageKey;
    std::uint64_t done = 0;
    std::optional<std::uint64_t> total;
};

struct Options {
    std::stop_token stop;
    std::function<void(const Progress&)> progress;
};

template<class T>
using Result = data::Result<T>;

Result<Workbook> readWorkbook(Format format, const std::filesystem::path& source,
                              const Options& options = {}) noexcept;
Result<std::filesystem::path> writeWorkbook(Format format, const std::filesystem::path& target,
                                           const Workbook& workbook, const Options& options = {}) noexcept;
Result<std::vector<data::Table>> sheetsToTables(const Workbook& workbook, const Options& options = {}) noexcept;
Result<documents::Document> sheetToDocument(const Sheet& sheet, const Options& options = {}) noexcept;

Result<std::vector<std::string>> listSqliteTables(const std::filesystem::path& source,
                                                const Options& options = {}) noexcept;
Result<Sheet> readSqliteTable(const std::filesystem::path& source, std::string_view table,
                             const Options& options = {}) noexcept;
Result<Workbook> readSqlite(const std::filesystem::path& source, const Options& options = {}) noexcept;
Result<std::filesystem::path> writeSqlite(const std::filesystem::path& target, const Workbook& workbook,
                                         const Options& options = {}) noexcept;

}

