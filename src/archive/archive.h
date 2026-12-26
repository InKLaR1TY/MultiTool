#pragma once

#include "formats/encoding.h"

#include <chrono>
#include <filesystem>
#include <functional>
#include <optional>
#include <span>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

namespace mt::archive {

using formats::Result;
using formats::Status;

enum class Format { Auto, Zip, SevenZip, Tar, Gzip, Bzip2, Xz, Zstd, Rar, Iso };
enum class Stage { Scan, Read, Write, Verify };

struct Limits {
    std::uint64_t maxInputBytes = 64ull << 30;
    std::uint64_t maxOutputBytes = 32ull << 30;
    std::uint64_t maxEntryBytes = 16ull << 30;
    std::uint64_t maxEntries = 50000;
    std::uint64_t maxRatio = 1000;
    std::uint64_t ratioAllowance = 512ull << 20;
    std::size_t maxDepth = 64;
};

struct Progress {
    Stage stage;
    std::uint64_t bytes;
    std::optional<std::uint64_t> total;
};

struct Options {
    Format format = Format::Auto;
    Limits limits;
    std::filesystem::path sevenZip;
    std::optional<std::string_view> password;
    std::optional<formats::Encoding> zipNameEncoding;
    std::chrono::milliseconds stall = std::chrono::minutes(2);
    std::stop_token stop;
    std::function<void(const Progress&)> progress;
};

struct CreateOptions : Options {
    std::optional<std::uint64_t> volumeBytes;
};

struct Entry {
    std::string name;
    std::uint64_t size = 0;
    bool directory = false;
    bool encrypted = false;
    bool operator==(const Entry&) const = default;
};

struct Notice {
    std::string key;
};

struct Listing {
    std::vector<Entry> entries;
    std::vector<Notice> notices;
};

struct Output {
    std::vector<std::filesystem::path> paths;
    std::vector<Notice> notices;
    bool wrapped = false;
};

Result<Listing> listArchive(const std::filesystem::path& input, const Options& options = {}) noexcept;
Status testArchive(const std::filesystem::path& input, const Options& options = {}) noexcept;
Result<Output> extractArchive(const std::filesystem::path& input, const std::filesystem::path& targetDirectory,
    const Options& options = {}) noexcept;
Result<Output> createArchive(std::span<const std::filesystem::path> sources, const std::filesystem::path& target,
    const CreateOptions& options = {}) noexcept;

}
