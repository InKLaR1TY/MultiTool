#pragma once

#include "deflate.h"
#include "encoding.h"
#include "safe_folder.h"

#include <functional>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace mt::formats {

struct ZipEntry {
    std::string name;
    std::uint64_t size = 0;
    std::uint64_t compressedSize = 0;
    std::uint64_t headerOffset = 0;
    std::uint32_t crc32 = 0;
    std::uint16_t method = 0;
    std::optional<std::int64_t> modifiedUnix;
    bool directory = false;
    bool encrypted = false;
    bool link = false;

    bool readable() const { return !encrypted && (method == 0 || method == 8); }
};

struct ZipOpenOptions {
    std::optional<Encoding> nameEncoding;
    std::uint64_t maxEntries = 1000000;
    std::uint64_t maxTotalBytes = ExtractLimits{}.maxTotalBytes;
};

class ZipReader {
public:
    static Result<ZipReader> open(const std::filesystem::path& path, const ZipOpenOptions& options = {});
    static Result<ZipReader> open(std::shared_ptr<RandomAccess> file, const ZipOpenOptions& options = {});
    static Result<ZipReader> open(Bytes bytes, const ZipOpenOptions& options = {});

    const std::vector<ZipEntry>& entries() const { return entries_; }
    const ZipEntry* find(std::string_view name) const;
    Encoding nameEncoding() const { return nameEncoding_; }
    std::uint64_t archiveSize() const { return file_->size(); }

    Result<std::unique_ptr<ByteSource>> openEntry(const ZipEntry& entry, std::stop_token stop = {}) const;
    Result<Bytes> read(const ZipEntry& entry, std::uint64_t maxBytes, std::stop_token stop = {}) const;
    Result<Bytes> read(std::string_view name, std::uint64_t maxBytes, std::stop_token stop = {}) const;

private:
    friend class ZipWriter;
    struct ReadLayout;
    ZipReader() = default;
    std::uint64_t dataOffset(const ZipEntry& entry) const;
    void prepareReadLayout(const std::stop_token& stop) const;

    std::shared_ptr<RandomAccess> file_;
    std::vector<ZipEntry> entries_;
    std::vector<std::uint32_t> byName_;
    std::shared_ptr<ReadLayout> readLayout_;
    Encoding nameEncoding_ = Encoding::Utf8;
    std::uint64_t shift_ = 0;
    std::uint64_t directoryStart_ = 0;
    std::uint64_t maxTotalBytes_ = 0;
    bool totalTooLarge_ = false;
};

enum class UnsafeEntries { Refuse, Skip };

struct ExtractOptions {
    ExtractLimits limits;
    UnsafeEntries unsafe = UnsafeEntries::Refuse;
    std::function<bool(const ZipEntry&)> filter;
    std::function<void(std::uint64_t done, std::uint64_t total)> progress;
    std::stop_token stop;
};

struct ExtractNote {
    std::string key;
    std::string entry;
};

struct ExtractReport {
    std::vector<std::filesystem::path> files;
    std::vector<ExtractNote> notes;
    std::uint64_t bytes = 0;
};

Result<ExtractReport> extractZip(const ZipReader& archive, const std::filesystem::path& folder, const ExtractOptions& options = {});
Status testZip(const ZipReader& archive, const ExtractLimits& limits = {}, std::stop_token stop = {});

enum class ZipMethod { Stored, Deflate };

struct ZipAddOptions {
    ZipMethod method = ZipMethod::Deflate;
    DeflateLevel level = DeflateLevel::Good;
    std::optional<std::int64_t> modifiedUnix;
    std::optional<std::uint64_t> expectedSize;
    std::stop_token stop;
};

class ZipWriter {
public:
    explicit ZipWriter(SeekableSink& output) : output_(output) {}
    ZipWriter(const ZipWriter&) = delete;
    ZipWriter& operator=(const ZipWriter&) = delete;

    Status add(std::string_view name, ByteView content, const ZipAddOptions& options = {});
    Status add(std::string_view name, ByteSource& content, const ZipAddOptions& options = {});
    Status addFile(std::string_view name, const std::filesystem::path& file, const ZipAddOptions& options = {});
    Status addDirectory(std::string_view name, const ZipAddOptions& options = {});
    Status copy(const ZipReader& archive, const ZipEntry& entry, std::string_view name, std::stop_token stop = {});
    Status finish();

private:
    struct Record {
        std::string name;
        std::uint64_t size = 0;
        std::uint64_t compressedSize = 0;
        std::uint64_t offset = 0;
        std::uint32_t crc32 = 0;
        std::uint32_t dosTime = 0;
        std::uint16_t method = 0;
        std::optional<std::int64_t> modifiedUnix;
        bool directory = false;
        bool wide = false;
    };

    Record begin(std::string_view name, bool directory, std::optional<std::int64_t> modifiedUnix);
    void writeLocal(const Record& record);
    void patchLocal(const Record& record);
    void write(ByteView bytes);
    void addContent(Record record, ByteSource& content, const ZipAddOptions& options, std::optional<std::uint64_t> size);
    Status ready() const;
    Status run(const std::function<void()>& work);

    SeekableSink& output_;
    std::uint64_t position_ = 0;
    std::vector<Record> records_;
    std::set<std::string, std::less<>> names_;
    std::optional<Error> failure_;
    bool finished_ = false;
};

}
