#pragma once

#include "archive.h"

#include "formats/safe_folder.h"
#include "shared/temp_marker.h"
#include "shared/win_handle.h"

#include <map>
#include <memory>

namespace mt::archive::detail {

namespace fs = std::filesystem;
using formats::ByteSource;
using formats::ByteView;
using formats::Error;
inline constexpr std::size_t metadataLimit = 32u << 20;
inline constexpr std::size_t pathLimit = 4096;
inline constexpr std::size_t volumeLimit = 4096;

struct Failure { Error error; };

[[noreturn]] void fail(std::string_view reason, std::string detail = {});
[[noreturn]] void rethrowFormat(const Error& error);
void checkStop(const Options& options);
void report(const Options& options, Stage stage, std::uint64_t bytes, std::optional<std::uint64_t> total = {});
void checkRatio(std::uint64_t bytes, std::uint64_t packed, const Limits& limits);

template<class T>
T need(Result<T> result) {
    if (!result) rethrowFormat(result.error());
    return *std::move(result);
}

inline void need(Status result) {
    if (!result) rethrowFormat(result.error());
}

template<class Function>
auto guard(Function&& function) noexcept -> Result<decltype(function())> {
    try {
        if constexpr (std::is_void_v<decltype(function())>) {
            function();
            return {};
        } else {
            return function();
        }
    } catch (Failure& failure) {
        return std::move(failure.error);
    } catch (const std::bad_alloc&) {
        return Error{"error.archive.limit", {}};
    } catch (...) {
        return Error{"error.archive.io", {}};
    }
}

std::string utf8(std::wstring_view value);
std::wstring wide(std::string_view value);
fs::path fullPath(const fs::path& path);
fs::path relativeName(std::string_view name, const Limits& limits);
fs::path archiveStem(const fs::path& input, const Limits& limits);
bool isRegularFile(const fs::path& path);
void checkAncestors(const fs::path& path);
std::size_t readSome(ByteSource& source, std::span<std::uint8_t> bytes);
void readExact(ByteSource& source, std::span<std::uint8_t> bytes);

class SizedSource final : public ByteSource {
public:
    SizedSource(ByteSource& source, std::uint64_t size, bool checkEnd = false)
        : source_(source), remaining_(size), checkEnd_(checkEnd) {}
    Result<std::size_t> read(std::span<std::uint8_t> bytes) override;
private:
    ByteSource& source_;
    std::uint64_t remaining_;
    bool checkEnd_;
};

struct OrdinalLess {
    bool operator()(const fs::path& left, const fs::path& right) const;
};

class Manifest {
public:
    Manifest(const Options& options, std::uint64_t packed) : options_(options), packed_(packed) {}
    fs::path add(Entry entry);
    const std::vector<Entry>& entries() const { return entries_; }
    const auto& nodes() const { return nodes_; }
    std::uint64_t bytes() const { return bytes_; }
    Listing listing() const { return {entries_, {}}; }
private:
    struct Node {
        bool directory;
        bool explicitEntry;
        std::uint64_t size;
    };
    void addNode(const fs::path& path, Node node);
    const Options& options_;
    std::uint64_t packed_;
    std::uint64_t bytes_ = 0;
    std::size_t nameBytes_ = 0;
    std::vector<Entry> entries_;
    std::map<fs::path, Node, OrdinalLess> nodes_;
};

class TempDirectory {
public:
    explicit TempDirectory(const fs::path& parent);
    ~TempDirectory();
    TempDirectory(const TempDirectory&) = delete;
    TempDirectory& operator=(const TempDirectory&) = delete;
    const fs::path& path() const { return path_; }
private:
    fs::path path_;
    TempMarker marker_;
};

fs::path publish(const fs::path& from, const fs::path& target, bool directory);
void verifyTree(const fs::path& root, const Manifest& manifest, const Options& options);
std::size_t topLevelCount(const Manifest& manifest);
std::vector<fs::path> publishTree(const fs::path& payload, const fs::path& target,
    const fs::path& input, const Manifest& manifest, const Options& options);

struct LockedInput {
    LockedInput(const fs::path& path, const Options& options);
    fs::path path;
    std::vector<WinHandle> locks;
    std::uint64_t size = 0;
    bool split = false;
};
std::vector<fs::path> volumes(const fs::path& first);
std::uint64_t volumeNumber(const fs::path& path);
Format inferFormat(const fs::path& path, Format requested);

using ConsumeEntry = std::function<void(const Entry&, ByteSource&, std::optional<std::int64_t>)>;
using WatchProcess = std::function<void()>;

DWORD attributes(const fs::path& path);
void drain(ByteSource& source);
std::uint64_t unpackedLimit(std::uint64_t packed, const Limits& limits);
fs::path systemTar();

class Process final : public ByteSource {
public:
    Process(const fs::path& executable, const std::vector<std::wstring>& args, const fs::path& directory,
        std::string_view input, const Options& options, WatchProcess watch = {});
    ~Process() override;
    Result<std::size_t> read(std::span<std::uint8_t> bytes) override;
    void finish();
private:
    void tick();
    WinHandle output_;
    WinHandle child_;
    WinHandle job_;
    const Options& options_;
    WatchProcess watch_;
    std::chrono::steady_clock::time_point polled_;
    std::chrono::steady_clock::time_point active_;
    std::uint64_t transferred_ = 0;
    bool ended_ = false;
    bool suppliedPassword_ = false;
};

bool gzipHoldsTar(const LockedInput& input, const Options& options);
void readGzip(const LockedInput& input, const Options& options, const ConsumeEntry& consume);
void readTar(const LockedInput& input, Format format, const Options& options, const ConsumeEntry& consume, Listing& extras);

struct Source {
    Entry entry;
    fs::path path;
};
void createTar(Format format, const std::vector<Source>& sources, const fs::path& output, const Options& options);
void createSystemSevenZip(const fs::path& directory, const std::vector<fs::path>& names, const fs::path& output, const Options& options);

fs::path sevenZipTool(const Options& options);
std::vector<Entry> listSevenZip(const LockedInput& input, const Options& options);
void testSevenZip(const LockedInput& input, const Options& options);
void extractSevenZip(const LockedInput& input, const Options& options, const fs::path& directory, const Manifest& manifest);
void createSevenZip(Format format, const fs::path& directory, const std::vector<fs::path>& names, const fs::path& output,
    const CreateOptions& options);

enum class ZipRead { Done, NeedsPassword, NeedsEngine };
ZipRead readZip(const LockedInput& input, const Options& options, const ConsumeEntry& consume, bool payload, Listing& extras);
void createZip(const std::vector<Source>& sources, const fs::path& output, const Options& options);
WatchProcess watchOutput(const fs::path& directory, const fs::path& base, bool split, const Options& options);
WatchProcess watchTree(const fs::path& directory, std::uint64_t maxBytes, std::size_t maxCount, const Options& options);

}
