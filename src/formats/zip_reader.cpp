#include "zip.h"

#include "codepages.h"
#include "detail.h"
#include "zip_layout.h"

#include <windows.h>

#include <algorithm>
#include <mutex>
#include <numeric>

namespace mt::formats {

namespace {

std::optional<std::int64_t> unixFromDosTime(std::uint32_t dosTime) {
    if (!dosTime) return std::nullopt;
    const auto date = static_cast<WORD>(dosTime >> 16);
    const auto time = static_cast<WORD>(dosTime);
    const SYSTEMTIME local{static_cast<WORD>(1980 + (date >> 9)), static_cast<WORD>(date >> 5 & 15), 0, static_cast<WORD>(date & 31),
        static_cast<WORD>(time >> 11), static_cast<WORD>(time >> 5 & 63), static_cast<WORD>((time & 31) * 2), 0};
    SYSTEMTIME universal{};
    FILETIME file{};
    if (!TzSpecificLocalTimeToSystemTime(nullptr, &local, &universal) || !SystemTimeToFileTime(&universal, &file)) return std::nullopt;
    const std::uint64_t ticks = static_cast<std::uint64_t>(file.dwHighDateTime) << 32 | file.dwLowDateTime;
    return static_cast<std::int64_t>(ticks / 10000000) - 11644473600;
}

}

namespace detail {

std::uint32_t dosTimeFromUnix(std::int64_t unixSeconds) {
    constexpr std::uint32_t earliest = (1u << 5 | 1u) << 16;
    constexpr std::uint32_t latest = (127u << 9 | 12u << 5 | 31u) << 16 | 23u << 11 | 59u << 5 | 29u;
    if (unixSeconds < 315532800) return earliest;
    if (unixSeconds > 4354819200) return latest;
    const std::uint64_t ticks = static_cast<std::uint64_t>(unixSeconds + 11644473600) * 10000000;
    const FILETIME file{static_cast<DWORD>(ticks), static_cast<DWORD>(ticks >> 32)};
    SYSTEMTIME universal{};
    SYSTEMTIME local{};
    if (!FileTimeToSystemTime(&file, &universal) || !SystemTimeToTzSpecificLocalTime(nullptr, &universal, &local)) return earliest;
    if (local.wYear < 1980) return earliest;
    if (local.wYear > 2107) return latest;
    return static_cast<std::uint32_t>((local.wYear - 1980) << 9 | local.wMonth << 5 | local.wDay) << 16
        | static_cast<std::uint32_t>(local.wHour << 11 | local.wMinute << 5 | local.wSecond / 2);
}

}

namespace {

using detail::fail;
using detail::load16;
using detail::load32;
using detail::load64;
using detail::need;

constexpr std::size_t endSize = 22;
constexpr std::size_t centralSize = 46;
constexpr std::size_t localSize = 30;

class RangeSource final : public ByteSource {
public:
    RangeSource(std::shared_ptr<RandomAccess> file, std::uint64_t offset, std::uint64_t length)
        : file_(std::move(file)), offset_(offset), left_(length) {}

    Result<std::size_t> read(std::span<std::uint8_t> buffer) override {
        const std::size_t count = static_cast<std::size_t>(std::min<std::uint64_t>(buffer.size(), left_));
        if (!count) return std::size_t{0};
        if (const Status status = file_->readAt(offset_, buffer.first(count)); !status) return status.error();
        offset_ += count;
        left_ -= count;
        return count;
    }

private:
    std::shared_ptr<RandomAccess> file_;
    std::uint64_t offset_;
    std::uint64_t left_;
};

class EntrySource final : public ByteSource {
public:
    EntrySource(std::shared_ptr<RandomAccess> file, std::uint64_t offset, const ZipEntry& entry, std::stop_token stop)
        : range_(std::move(file), offset, entry.compressedSize), entry_(entry), stop_(std::move(stop)) {
        if (entry.method == 8) {
            inflater_ = std::make_unique<InflateSource>(range_, InflateOptions{entry.size, DeflateFormat::Raw, stop_});
        }
    }

    Result<std::size_t> read(std::span<std::uint8_t> buffer) override {
        if (failure_) return *failure_;
        auto result = detail::guarded([&]() -> std::size_t {
            if (buffer.empty()) return 0;
            detail::checkStop(stop_);
            auto part = inflater_ ? inflater_->read(buffer) : range_.read(buffer);
            if (!part) {
                if (part.error().key == "error.formats.too_large") fail("zip.corrupt", entry_.name);
                fail(std::string_view(part.error().key).substr(std::string_view("error.formats.").size()), entry_.name);
            }
            crc_.update(ByteView(buffer).first(*part));
            produced_ += *part;
            if (!*part) {
                if (produced_ != entry_.size) fail("zip.corrupt", entry_.name);
                if (crc_.value() != entry_.crc32) fail("checksum", entry_.name);
            }
            return *part;
        });
        if (!result) failure_ = result.error();
        return result;
    }

private:
    RangeSource range_;
    ZipEntry entry_;
    std::stop_token stop_;
    std::unique_ptr<InflateSource> inflater_;
    Crc32 crc_;
    std::uint64_t produced_ = 0;
    std::optional<Error> failure_;
};

class NullSink final : public ByteSink {
public:
    Status write(ByteView) override { return {}; }
};

struct Directory {
    std::uint64_t start = 0;
    std::uint64_t size = 0;
    std::uint64_t offset = 0;
    std::uint64_t count = 0;
    bool wide = false;
};

Directory findDirectory(RandomAccess& file) {
    const std::uint64_t size = file.size();
    if (size < endSize) fail("zip.not_zip");
    const std::size_t tailSize = static_cast<std::size_t>(std::min<std::uint64_t>(size, endSize + 65535));
    Bytes tail(tailSize);
    need(file.readAt(size - tailSize, tail));
    std::size_t position = tailSize - endSize + 1;
    bool found = false;
    while (position-- > 0) {
        if (load32(tail.data() + position) == detail::zipEndSignature
            && position + endSize + load16(tail.data() + position + 20) <= tailSize) {
            found = true;
            break;
        }
    }
    if (!found) {
        Bytes head(4);
        need(file.readAt(0, head));
        fail(load32(head.data()) == detail::zipLocalSignature ? "truncated" : "zip.not_zip");
    }
    const std::uint8_t* end = tail.data() + position;
    const std::uint64_t endOffset = size - tailSize + position;
    Directory directory{endOffset, load32(end + 12), load32(end + 16), load16(end + 10)};
    if (load16(end + 4) != 0 && load16(end + 4) != 0xFFFF) fail("zip.multi_volume");
    if (endOffset >= 20) {
        Bytes locator(20);
        need(file.readAt(endOffset - 20, locator));
        if (load32(locator.data()) == detail::zipWideLocatorSignature) {
            Bytes wide(56);
            std::uint64_t wideOffset = load64(locator.data() + 8);
            const auto matches = [&](std::uint64_t offset) {
                return offset <= endOffset - 20 && endOffset - 20 - offset >= 56 && file.readAt(offset, wide)
                    && load32(wide.data()) == detail::zipWideEndSignature;
            };
            if (!matches(wideOffset)) {
                if (endOffset < 76) fail("zip.corrupt", "zip64");
                wideOffset = endOffset - 76;
                if (!matches(wideOffset)) fail("zip.corrupt", "zip64");
            }
            directory = {wideOffset, load64(wide.data() + 40), load64(wide.data() + 48), load64(wide.data() + 32), true};
        }
    }
    if (directory.size > directory.start) fail("zip.corrupt", "directory size");
    directory.start -= directory.size;
    return directory;
}

struct ExtraFields {
    std::optional<std::int64_t> modified;
    std::string unicodeName;
};

ExtraFields readExtra(ByteView extra, ByteView rawName, ZipEntry& entry) {
    ExtraFields fields;
    while (extra.size() >= 4) {
        const std::uint16_t id = load16(extra.data());
        const std::size_t length = load16(extra.data() + 2);
        if (length > extra.size() - 4) break;
        ByteView data = extra.subspan(4, length);
        extra = extra.subspan(4 + length);
        if (id == detail::zipWideExtra) {
            for (std::uint64_t* value : {&entry.size, &entry.compressedSize, &entry.headerOffset}) {
                if (*value != detail::zipWideMark) continue;
                if (data.size() < 8) fail("zip.corrupt", "zip64 sizes");
                *value = load64(data.data());
                data = data.subspan(8);
            }
        } else if (id == detail::zipTimeExtra && data.size() >= 5 && (data[0] & 1)) {
            fields.modified = static_cast<std::int32_t>(load32(data.data() + 1));
        } else if (id == detail::zipNtfsExtra && data.size() >= 16 && load16(data.data() + 4) == 1 && !fields.modified) {
            fields.modified = static_cast<std::int64_t>(load64(data.data() + 8) / 10000000) - 11644473600;
        } else if (id == detail::zipUnicodeNameExtra && data.size() > 5 && data[0] == 1 && load32(data.data() + 1) == crc32(rawName)) {
            fields.unicodeName = asText(data.subspan(5));
        }
    }
    return fields;
}

bool validUtf8(std::string_view text) {
    for (std::size_t position = 0; position < text.size();) {
        const auto letter = detail::readUtf8(text, position);
        if (!letter.valid) return false;
        position += letter.length;
    }
    return true;
}

Encoding detectNames(ByteView names) {
    if (validUtf8(asText(names))) return Encoding::Utf8;
    constexpr std::array<std::pair<Encoding, double>, 4> candidates{{
        {Encoding::Cp866, 0.5}, {Encoding::Windows1251, 0}, {Encoding::Cp437, 0}, {Encoding::Windows1252, -1},
    }};
    Encoding best = Encoding::Cp866;
    double bestScore = -1e300;
    for (const auto& [encoding, bias] : candidates) {
        const double score = detail::scoreEncoding(names, encoding) + bias;
        if (score > bestScore) {
            best = encoding;
            bestScore = score;
        }
    }
    return best;
}

bool isPlainAscii(std::string_view text) {
    return std::all_of(text.begin(), text.end(), [](char letter) { return static_cast<unsigned char>(letter) < 0x80; });
}

void checkOverlap(const std::vector<const ZipEntry*>& entries) {
    std::vector<std::pair<std::uint64_t, std::uint64_t>> ranges;
    ranges.reserve(entries.size());
    for (const ZipEntry* entry : entries) ranges.emplace_back(entry->headerOffset, entry->headerOffset + localSize + entry->compressedSize);
    std::sort(ranges.begin(), ranges.end());
    for (std::size_t index = 1; index < ranges.size(); ++index) {
        if (ranges[index].first < ranges[index - 1].second) fail("zip.overlap");
    }
}

std::uint64_t addSizes(std::uint64_t left, std::uint64_t right) {
    return right > std::numeric_limits<std::uint64_t>::max() - left ? std::numeric_limits<std::uint64_t>::max() : left + right;
}

void checkReadable(const ZipEntry& entry) {
    if (entry.encrypted) fail("zip.encrypted", entry.name);
    if (!entry.readable()) fail("zip.method", std::to_string(entry.method) + " " + entry.name);
}

}

struct ZipReader::ReadLayout {
    struct Range {
        std::size_t index;
        std::uint64_t data;
    };

    std::once_flag initialized;
    Status status;
    std::vector<Range> ranges;
};

Result<ZipReader> ZipReader::open(const std::filesystem::path& path, const ZipOpenOptions& options) {
    return detail::guarded([&] {
        return need(open(std::shared_ptr<RandomAccess>(need(InputFile::open(path))), options));
    });
}

Result<ZipReader> ZipReader::open(Bytes bytes, const ZipOpenOptions& options) {
    return detail::guarded([&] {
        return need(open(std::shared_ptr<RandomAccess>(std::make_shared<MemoryFile>(std::move(bytes))), options));
    });
}

Result<ZipReader> ZipReader::open(std::shared_ptr<RandomAccess> file, const ZipOpenOptions& options) {
    return detail::guarded([&] {
        ZipReader reader;
        reader.file_ = std::move(file);
        reader.readLayout_ = std::make_shared<ReadLayout>();
        reader.maxTotalBytes_ = options.maxTotalBytes;
        const Directory directory = findDirectory(*reader.file_);
        if (directory.count > options.maxEntries || directory.size > 1u << 30) {
            fail("too_many_files", std::to_string(options.maxEntries));
        }
        reader.directoryStart_ = directory.start;
        if (directory.start < directory.offset) fail("zip.corrupt", "directory offset");
        reader.shift_ = directory.start - directory.offset;

        Bytes central(static_cast<std::size_t>(directory.size));
        need(reader.file_->readAt(directory.start, central));
        if (reader.shift_ && directory.size >= 4 && load32(central.data()) != detail::zipCentralSignature) {
            reader.shift_ = 0;
            reader.directoryStart_ = directory.offset;
            need(reader.file_->readAt(directory.offset, central));
        }

        std::vector<std::size_t> undecoded;
        Bytes undecodedNames;
        std::size_t position = 0;
        std::uint64_t remainingBytes = options.maxTotalBytes;
        while (central.size() - position >= centralSize) {
            const std::uint8_t* header = central.data() + position;
            if (load32(header) != detail::zipCentralSignature) break;
            if (reader.entries_.size() >= options.maxEntries) fail("too_many_files", std::to_string(options.maxEntries));
            const std::size_t nameLength = load16(header + 28);
            const std::size_t extraLength = load16(header + 30);
            const std::size_t length = centralSize + nameLength + extraLength + load16(header + 32);
            if (length > central.size() - position) fail("zip.corrupt", "directory");
            const std::uint16_t flags = load16(header + 8);
            const std::uint8_t system = header[5];
            const std::uint32_t attributes = load32(header + 38);
            const ByteView rawName(header + centralSize, nameLength);

            ZipEntry entry;
            entry.method = load16(header + 10);
            entry.crc32 = load32(header + 16);
            entry.compressedSize = load32(header + 20);
            entry.size = load32(header + 24);
            entry.headerOffset = load32(header + 42);
            entry.encrypted = flags & 1;
            const ExtraFields extra = readExtra({header + centralSize + nameLength, extraLength}, rawName, entry);
            entry.modifiedUnix = extra.modified ? extra.modified : unixFromDosTime(load32(header + 12));
            if (entry.size > remainingBytes) reader.totalTooLarge_ = true;
            else remainingBytes -= entry.size;
            entry.name = extra.unicodeName.empty() ? std::string(asText(rawName)) : extra.unicodeName;
            const unsigned mode = attributes >> 16 & 0xF000;
            const bool unixSystem = system == 3 || system == 19;
            entry.link = unixSystem ? mode != 0 && mode != 0x8000 && mode != 0x4000 : (attributes & 0x400) != 0;
            entry.directory = entry.name.ends_with('/') || entry.name.ends_with('\\') || (!unixSystem && (attributes & 0x10)) || (unixSystem && mode == 0x4000);
            if (entry.headerOffset > reader.directoryStart_ - reader.shift_
                || entry.compressedSize > reader.directoryStart_ - reader.shift_ - entry.headerOffset) {
                fail("zip.corrupt", "entry range");
            }
            if (extra.unicodeName.empty() && !(flags & detail::zipUtf8Flag) && !isPlainAscii(entry.name)) {
                undecoded.push_back(reader.entries_.size());
                undecodedNames.insert(undecodedNames.end(), rawName.begin(), rawName.end());
                undecodedNames.push_back('\n');
            }
            reader.entries_.push_back(std::move(entry));
            position += length;
        }
        const bool countMatches = directory.wide ? reader.entries_.size() == directory.count
            : (reader.entries_.size() & 0xFFFF) == directory.count;
        if (!countMatches) fail("zip.corrupt", "entry count");

        if (!undecoded.empty()) {
            reader.nameEncoding_ = options.nameEncoding ? *options.nameEncoding : detectNames(undecodedNames);
            for (const std::size_t index : undecoded) {
                std::string& name = reader.entries_[index].name;
                name = need(decodeText(asBytes(name), reader.nameEncoding_)).utf8;
            }
        }
        for (ZipEntry& entry : reader.entries_) {
            if (!validUtf8(entry.name)) entry.name = need(decodeText(asBytes(entry.name), Encoding::Utf8)).utf8;
            std::replace(entry.name.begin(), entry.name.end(), '\\', '/');
            if (entry.directory && !entry.name.ends_with('/')) entry.name += '/';
        }
        reader.byName_.resize(reader.entries_.size());
        std::iota(reader.byName_.begin(), reader.byName_.end(), 0u);
        std::stable_sort(reader.byName_.begin(), reader.byName_.end(), [&](std::uint32_t left, std::uint32_t right) {
            return reader.entries_[left].name < reader.entries_[right].name;
        });
        return reader;
    });
}

const ZipEntry* ZipReader::find(std::string_view name) const {
    const auto place = std::upper_bound(byName_.begin(), byName_.end(), name,
        [&](std::string_view value, std::uint32_t index) { return value < entries_[index].name; });
    if (place == byName_.begin() || entries_[*(place - 1)].name != name) return nullptr;
    return &entries_[*(place - 1)];
}

std::uint64_t ZipReader::dataOffset(const ZipEntry& entry) const {
    if (entry.headerOffset > directoryStart_ - shift_) fail("zip.corrupt", entry.name);
    const std::uint64_t offset = entry.headerOffset + shift_;
    if (localSize > directoryStart_ - offset) fail("zip.corrupt", entry.name);
    std::array<std::uint8_t, localSize> header;
    need(file_->readAt(offset, header));
    if (load32(header.data()) != detail::zipLocalSignature) fail("zip.corrupt", entry.name);
    const std::uint64_t length = localSize + load16(header.data() + 26) + load16(header.data() + 28);
    if (length > directoryStart_ - offset || entry.compressedSize > directoryStart_ - offset - length) fail("zip.corrupt", entry.name);
    return offset + length;
}

void ZipReader::prepareReadLayout(const std::stop_token& stop) const {
    std::call_once(readLayout_->initialized, [&] {
        auto status = detail::guarded([&] {
            std::vector<ReadLayout::Range> ranges;
            ranges.reserve(entries_.size());
            for (std::size_t index = 0; index < entries_.size(); ++index) ranges.push_back({index, 0});
            std::sort(ranges.begin(), ranges.end(), [&](const auto& left, const auto& right) {
                return entries_[left.index].headerOffset < entries_[right.index].headerOffset;
            });
            std::uint64_t previousEnd = 0;
            for (auto& range : ranges) {
                detail::checkStop(stop);
                const ZipEntry& entry = entries_[range.index];
                if (entry.headerOffset + shift_ < previousEnd) {
                    throw detail::Failure{{"error.formats.zip.overlap", entry.name}};
                }
                range.data = dataOffset(entry);
                previousEnd = range.data + entry.compressedSize;
            }
            readLayout_->ranges = std::move(ranges);
        });
        detail::checkStop(stop);
        readLayout_->status = std::move(status);
    });
    detail::checkStop(stop);
    need(readLayout_->status);
}

Result<std::unique_ptr<ByteSource>> ZipReader::openEntry(const ZipEntry& entry, std::stop_token stop) const {
    return detail::guarded([&]() -> std::unique_ptr<ByteSource> {
        checkReadable(entry);
        if (entry.method == 0 && entry.compressedSize != entry.size) fail("zip.corrupt", entry.name);
        return std::make_unique<EntrySource>(file_, dataOffset(entry), entry, std::move(stop));
    });
}

Result<Bytes> ZipReader::read(const ZipEntry& entry, std::uint64_t maxBytes, std::stop_token stop) const {
    return detail::guarded([&] {
        detail::checkStop(stop);
        if (entry.size > maxBytes) fail("too_large", entry.name);
        if (totalTooLarge_) throw detail::Failure{{"error.formats.zip.total_size", std::to_string(maxTotalBytes_)}};
        prepareReadLayout(stop);
        const auto& ranges = readLayout_->ranges;
        const auto range = std::lower_bound(ranges.begin(), ranges.end(), entry.headerOffset,
            [&](const auto& item, std::uint64_t offset) { return entries_[item.index].headerOffset < offset; });
        if (range == ranges.end()) fail("zip.corrupt", entry.name);
        const ZipEntry& actual = entries_[range->index];
        if (actual.headerOffset != entry.headerOffset || actual.name != entry.name || actual.size != entry.size
            || actual.compressedSize != entry.compressedSize || actual.method != entry.method || actual.crc32 != entry.crc32) {
            fail("zip.corrupt", entry.name);
        }
        checkReadable(actual);
        if (actual.method == 0 && actual.compressedSize != actual.size) fail("zip.corrupt", entry.name);
        EntrySource source(file_, range->data, actual, std::move(stop));
        return need(readAll(source, maxBytes));
    });
}

Result<Bytes> ZipReader::read(std::string_view name, std::uint64_t maxBytes, std::stop_token stop) const {
    return detail::guarded([&] {
        const ZipEntry* entry = find(name);
        if (!entry) fail("zip.missing_entry", std::string(name));
        return need(read(*entry, maxBytes, std::move(stop)));
    });
}

Result<ExtractReport> extractZip(const ZipReader& archive, const std::filesystem::path& folder, const ExtractOptions& options) {
    return detail::guarded([&] {
        ExtractReport report;
        std::vector<const ZipEntry*> chosen;
        std::uint64_t total = 0;
        for (const ZipEntry& entry : archive.entries()) {
            if (options.filter && !options.filter(entry)) continue;
            if (entry.link) {
                report.notes.push_back({"notice.formats.link_skipped", entry.name});
                continue;
            }
            const auto name = safeRelativeName(entry.name);
            if (!name) {
                if (options.unsafe == UnsafeEntries::Refuse) need(name);
                report.notes.push_back({"notice.formats.unsafe_skipped", entry.name});
                continue;
            }
            if (!entry.directory) {
                checkReadable(entry);
                total = addSizes(total, entry.size);
            }
            if (name->changed) report.notes.push_back({"notice.formats.renamed", entry.name});
            chosen.push_back(&entry);
        }
        need(checkExtractLimits(options.limits, chosen.size(), total, archive.archiveSize()));
        checkOverlap(chosen);

        const auto target = need(SafeFolder::open(folder));
        ULARGE_INTEGER available{};
        if (GetDiskFreeSpaceExW(longPath(folder).c_str(), &available, nullptr, nullptr) && available.QuadPart < total) {
            fail("file.disk_full", std::to_string(total));
        }
        for (const ZipEntry* entry : chosen) {
            detail::checkStop(options.stop);
            if (entry->directory) {
                need(target->addDirectory(entry->name, options.stop));
                continue;
            }
            const auto content = need(archive.openEntry(*entry, options.stop));
            const auto progress = [&](std::uint64_t done) {
                if (options.progress) options.progress(report.bytes + done, total);
            };
            report.files.push_back(need(target->addFile(entry->name, *content, entry->modifiedUnix, options.stop, progress)));
            report.bytes += entry->size;
        }
        target->keep();
        return report;
    });
}

Status testZip(const ZipReader& archive, const ExtractLimits& limits, std::stop_token stop) {
    return detail::guarded([&] {
        std::vector<const ZipEntry*> files;
        std::uint64_t total = 0;
        for (const ZipEntry& entry : archive.entries()) {
            if (entry.directory) continue;
            files.push_back(&entry);
            total = addSizes(total, entry.size);
        }
        need(checkExtractLimits(limits, files.size(), total, archive.archiveSize()));
        checkOverlap(files);
        NullSink sink;
        for (const ZipEntry* entry : files) {
            const auto content = need(archive.openEntry(*entry, stop));
            need(copyAll(*content, sink, stop));
        }
    });
}

}
