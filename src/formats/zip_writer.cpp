#include "zip.h"

#include "detail.h"
#include "zip_layout.h"

#include <algorithm>

namespace mt::formats {

namespace {

using detail::append;
using detail::fail;
using detail::need;

constexpr std::uint64_t safeSmallSize = 0xFF000000;

class CountingSink final : public ByteSink {
public:
    CountingSink(ByteSink& output, std::uint64_t& position) : output_(output), position_(position) {}
    Status write(ByteView bytes) override {
        position_ += bytes.size();
        return output_.write(bytes);
    }

private:
    ByteSink& output_;
    std::uint64_t& position_;
};

class CheckedSource final : public ByteSource {
public:
    explicit CheckedSource(ByteSource& input) : input_(input) {}
    Result<std::size_t> read(std::span<std::uint8_t> buffer) override {
        auto count = input_.read(buffer);
        if (count) {
            crc_.update(ByteView(buffer).first(*count));
            size_ += *count;
        }
        return count;
    }
    std::uint32_t crc() const { return crc_.value(); }
    std::uint64_t size() const { return size_; }

private:
    ByteSource& input_;
    Crc32 crc_;
    std::uint64_t size_ = 0;
};

std::uint16_t flagsOf(std::string_view name) {
    const bool ascii = std::all_of(name.begin(), name.end(), [](char letter) { return static_cast<unsigned char>(letter) < 0x80; });
    return ascii ? std::uint16_t{0} : detail::zipUtf8Flag;
}

bool needsWide(std::uint64_t value) {
    return value >= detail::zipWideMark;
}

void appendTime(Bytes& bytes, const std::optional<std::int64_t>& modified) {
    if (!modified || *modified < std::numeric_limits<std::int32_t>::min() || *modified > std::numeric_limits<std::int32_t>::max()) return;
    append(bytes, detail::zipTimeExtra);
    append(bytes, std::uint16_t{5});
    append(bytes, std::uint8_t{1});
    append(bytes, static_cast<std::uint32_t>(*modified));
}

void appendText(Bytes& bytes, std::string_view text) {
    bytes.insert(bytes.end(), text.begin(), text.end());
}

}

Status ZipWriter::ready() const {
    if (failure_) return *failure_;
    if (finished_) return Error{"error.formats.zip.finished", {}};
    return {};
}

Status ZipWriter::run(const std::function<void()>& work) {
    if (const Status status = ready(); !status) return status;
    Status status = detail::guarded([&] { work(); });
    if (!status) failure_ = status.error();
    return status;
}

void ZipWriter::write(ByteView bytes) {
    need(output_.write(bytes));
    position_ += bytes.size();
}

ZipWriter::Record ZipWriter::begin(std::string_view name, bool directory, std::optional<std::int64_t> modifiedUnix) {
    Record record;
    record.name = name;
    std::replace(record.name.begin(), record.name.end(), '\\', '/');
    if (directory && !record.name.ends_with('/')) record.name += '/';
    if (!directory && record.name.ends_with('/')) fail("unsafe_path", record.name);
    need(safeRelativeName(record.name));
    if (record.name.size() > 65535) fail("unsafe_path", record.name.substr(0, 200));
    if (names_.contains(record.name)) fail("zip.duplicate_name", record.name);
    record.modifiedUnix = modifiedUnix;
    if (modifiedUnix) record.dosTime = detail::dosTimeFromUnix(*modifiedUnix);
    record.directory = directory;
    record.offset = position_;
    return record;
}

void ZipWriter::writeLocal(const Record& record) {
    Bytes extra;
    if (record.wide) {
        append(extra, detail::zipWideExtra);
        append(extra, std::uint16_t{16});
        append(extra, std::uint64_t{0});
        append(extra, std::uint64_t{0});
    }
    appendTime(extra, record.modifiedUnix);
    Bytes header;
    append(header, detail::zipLocalSignature);
    append(header, static_cast<std::uint16_t>(record.wide ? 45 : 20));
    append(header, flagsOf(record.name));
    append(header, record.method);
    append(header, record.dosTime);
    append(header, record.crc32);
    append(header, static_cast<std::uint32_t>(record.compressedSize));
    append(header, static_cast<std::uint32_t>(record.size));
    append(header, static_cast<std::uint16_t>(record.name.size()));
    append(header, static_cast<std::uint16_t>(extra.size()));
    appendText(header, record.name);
    header.insert(header.end(), extra.begin(), extra.end());
    write(header);
}

void ZipWriter::patchLocal(const Record& record) {
    const bool wideSizes = needsWide(record.size) || needsWide(record.compressedSize);
    Bytes sizes;
    append(sizes, record.crc32);
    append(sizes, wideSizes ? detail::zipWideMark : static_cast<std::uint32_t>(record.compressedSize));
    append(sizes, wideSizes ? detail::zipWideMark : static_cast<std::uint32_t>(record.size));
    need(output_.patch(record.offset + 14, sizes));
    if (!record.wide) return;
    Bytes extra;
    if (wideSizes) {
        append(extra, detail::zipWideExtra);
        append(extra, std::uint16_t{16});
        append(extra, record.size);
        append(extra, record.compressedSize);
    } else {
        append(extra, detail::zipPaddingExtra);
        append(extra, std::uint16_t{16});
        append(extra, std::uint16_t{0xA028});
        append(extra, std::uint16_t{12});
        extra.resize(20);
        Bytes version;
        append(version, std::uint16_t{20});
        need(output_.patch(record.offset + 4, version));
    }
    need(output_.patch(record.offset + 30 + record.name.size(), extra));
}

void ZipWriter::addContent(Record record, ByteSource& content, const ZipAddOptions& options, std::optional<std::uint64_t> size) {
    record.method = options.method == ZipMethod::Deflate && size != 0 ? std::uint16_t{8} : std::uint16_t{0};
    record.wide = !size || *size > safeSmallSize;
    writeLocal(record);
    const std::uint64_t start = position_;
    CheckedSource checked(content);
    CountingSink counted(output_, position_);
    if (record.method == 8) {
        DeflateSink deflater(counted, {.format = DeflateFormat::Raw, .level = options.level, .stop = options.stop});
        need(copyAll(checked, deflater, options.stop));
        need(deflater.finish());
    } else {
        need(copyAll(checked, counted, options.stop));
    }
    record.crc32 = checked.crc();
    record.size = checked.size();
    record.compressedSize = position_ - start;
    if (size && record.size != *size) fail("zip.size_changed", record.name);
    patchLocal(record);
    names_.insert(record.name);
    records_.push_back(std::move(record));
}

Status ZipWriter::add(std::string_view name, ByteView content, const ZipAddOptions& options) {
    return run([&] {
        MemorySource source(content);
        addContent(begin(name, false, options.modifiedUnix), source, options, content.size());
    });
}

Status ZipWriter::add(std::string_view name, ByteSource& content, const ZipAddOptions& options) {
    return run([&] { addContent(begin(name, false, options.modifiedUnix), content, options, options.expectedSize); });
}

Status ZipWriter::addFile(std::string_view name, const std::filesystem::path& file, const ZipAddOptions& options) {
    return detail::guarded([&] {
        need(ready());
        detail::checkStop(options.stop);
        const auto input = need(InputFile::open(file));
        auto modified = options.modifiedUnix;
        if (!modified) modified = need(input->modifiedUnix());
        need(run([&] { addContent(begin(name, false, modified), *input, options, input->size()); }));
    });
}

Status ZipWriter::addDirectory(std::string_view name, const ZipAddOptions& options) {
    return run([&] {
        Record record = begin(name, true, options.modifiedUnix);
        writeLocal(record);
        names_.insert(record.name);
        records_.push_back(std::move(record));
    });
}

Status ZipWriter::copy(const ZipReader& archive, const ZipEntry& entry, std::string_view name, std::stop_token stop) {
    return run([&] {
        if (entry.encrypted) fail("zip.encrypted", entry.name);
        Record record = begin(name, entry.directory, entry.modifiedUnix);
        record.method = entry.method;
        record.size = entry.size;
        record.compressedSize = entry.compressedSize;
        record.crc32 = entry.crc32;
        record.wide = needsWide(entry.size) || needsWide(entry.compressedSize);
        const std::uint64_t data = archive.dataOffset(entry);
        writeLocal(record);
        patchLocal(record);
        Bytes buffer(1u << 17);
        for (std::uint64_t done = 0; done < entry.compressedSize;) {
            detail::checkStop(stop);
            const auto part = std::span(buffer).first(static_cast<std::size_t>(std::min<std::uint64_t>(buffer.size(), entry.compressedSize - done)));
            need(archive.file_->readAt(data + done, part));
            write(part);
            done += part.size();
        }
        names_.insert(record.name);
        records_.push_back(std::move(record));
    });
}

Status ZipWriter::finish() {
    return run([&] {
        const std::uint64_t start = position_;
        for (const Record& record : records_) {
            Bytes wide;
            if (needsWide(record.size)) append(wide, record.size);
            if (needsWide(record.compressedSize)) append(wide, record.compressedSize);
            if (needsWide(record.offset)) append(wide, record.offset);
            Bytes extra;
            if (!wide.empty()) {
                append(extra, detail::zipWideExtra);
                append(extra, static_cast<std::uint16_t>(wide.size()));
                extra.insert(extra.end(), wide.begin(), wide.end());
            }
            appendTime(extra, record.modifiedUnix);
            const std::uint16_t version = wide.empty() ? std::uint16_t{20} : std::uint16_t{45};
            const auto narrow = [](std::uint64_t value) { return needsWide(value) ? detail::zipWideMark : static_cast<std::uint32_t>(value); };
            Bytes header;
            append(header, detail::zipCentralSignature);
            append(header, version);
            append(header, version);
            append(header, flagsOf(record.name));
            append(header, record.method);
            append(header, record.dosTime);
            append(header, record.crc32);
            append(header, narrow(record.compressedSize));
            append(header, narrow(record.size));
            append(header, static_cast<std::uint16_t>(record.name.size()));
            append(header, static_cast<std::uint16_t>(extra.size()));
            append(header, std::uint16_t{0});
            append(header, std::uint16_t{0});
            append(header, std::uint16_t{0});
            append(header, static_cast<std::uint32_t>(record.directory ? 0x10 : 0x20));
            append(header, narrow(record.offset));
            appendText(header, record.name);
            header.insert(header.end(), extra.begin(), extra.end());
            write(header);
        }
        const std::uint64_t size = position_ - start;
        const std::uint64_t count = records_.size();
        const bool wide = count >= 0xFFFF || needsWide(size) || needsWide(start);
        Bytes end;
        if (wide) {
            const std::uint64_t wideStart = position_;
            append(end, detail::zipWideEndSignature);
            append(end, std::uint64_t{44});
            append(end, std::uint16_t{45});
            append(end, std::uint16_t{45});
            append(end, std::uint32_t{0});
            append(end, std::uint32_t{0});
            append(end, count);
            append(end, count);
            append(end, size);
            append(end, start);
            append(end, detail::zipWideLocatorSignature);
            append(end, std::uint32_t{0});
            append(end, wideStart);
            append(end, std::uint32_t{1});
        }
        const auto shortCount = static_cast<std::uint16_t>(std::min<std::uint64_t>(count, 0xFFFF));
        append(end, detail::zipEndSignature);
        append(end, std::uint32_t{0});
        append(end, shortCount);
        append(end, shortCount);
        append(end, static_cast<std::uint32_t>(std::min<std::uint64_t>(size, detail::zipWideMark)));
        append(end, static_cast<std::uint32_t>(std::min<std::uint64_t>(start, detail::zipWideMark)));
        append(end, std::uint16_t{0});
        write(end);
        finished_ = true;
    });
}

}
