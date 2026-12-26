#include "internal.h"

#include "formats/deflate.h"
#include "shared/strings.h"

#include <algorithm>
#include <array>
#include <charconv>

namespace mt::archive::detail {
namespace {

constexpr std::size_t blockSize = 512;
constexpr std::size_t paxLimit = 64u << 10;

bool zeros(ByteView bytes) {
    return std::all_of(bytes.begin(), bytes.end(), [](auto byte) { return byte == 0; });
}

std::string_view field(ByteView bytes) {
    const auto text = formats::asText(bytes);
    return text.substr(0, text.find('\0'));
}

std::uint64_t number(std::string_view text, int base) {
    const auto first = text.find_first_not_of(' ');
    if (first == text.npos) fail("invalid");
    text = text.substr(first, text.find_last_not_of(' ') - first + 1);
    std::uint64_t value = 0;
    const auto parsed = std::from_chars(text.data(), text.data() + text.size(), value, base);
    if (parsed.ec != std::errc{} || parsed.ptr != text.data() + text.size()) fail("invalid");
    return value;
}

std::uint64_t tarSize(ByteView bytes) {
    if (!(bytes.front() & 0x80)) return number(field(bytes), 8);
    if (!zeros(bytes.first(bytes.size() - 8).subspan(1)) || bytes.front() != 0x80) fail("limit");
    std::uint64_t size = 0;
    for (auto byte : bytes.last(8)) size = (size << 8) | byte;
    return size;
}

void checksum(ByteView header) {
    std::uint64_t sum = 0;
    for (std::size_t index = 0; index < header.size(); ++index)
        sum += index >= 148 && index < 156 ? 32u : header[index];
    if (sum != number(field(header.subspan(148, 8)), 8)) fail("invalid");
}

constexpr std::int64_t latestTime = 900000000000;

std::optional<std::int64_t> tarTime(ByteView bytes) {
    if (bytes.front() & 0x80) return {};
    const auto text = field(bytes);
    if (text.find_first_not_of(' ') == text.npos) return {};
    const auto value = number(text, 8);
    if (value > static_cast<std::uint64_t>(latestTime)) return {};
    return static_cast<std::int64_t>(value);
}

std::optional<std::int64_t> paxTime(std::string_view value) {
    value = value.substr(0, value.find('.'));
    if (value.empty() || value.front() == '-') return {};
    const auto seconds = number(value, 10);
    if (seconds > static_cast<std::uint64_t>(latestTime)) return {};
    return static_cast<std::int64_t>(seconds);
}

struct Pax {
    std::optional<std::string> name;
    std::optional<std::uint64_t> size;
    std::optional<std::int64_t> modified;
    bool timed = false;
};

Pax paxFields(std::string_view text) {
    Pax pax;
    while (!text.empty()) {
        const auto space = text.find(' ');
        if (space == text.npos || space > 9) fail("invalid");
        const auto length = number(text.substr(0, space), 10);
        if (length <= space + 2 || length > text.size() || text[static_cast<std::size_t>(length - 1)] != '\n') fail("invalid");
        const auto record = text.substr(space + 1, static_cast<std::size_t>(length) - space - 2);
        const auto equals = record.find('=');
        if (equals == record.npos) fail("invalid");
        const auto key = record.substr(0, equals);
        const auto value = record.substr(equals + 1);
        if (key == "path") {
            if (pax.name || value.size() > pathLimit) fail("invalid");
            pax.name = value;
        } else if (key == "size") {
            if (pax.size) fail("invalid");
            pax.size = number(value, 10);
        } else if (key == "mtime") {
            pax.modified = paxTime(value);
            pax.timed = true;
        } else if (key.starts_with("GNU.sparse.") || key == "SCHILY.realsize") {
            fail("unsupported");
        }
        text.remove_prefix(static_cast<std::size_t>(length));
    }
    return pax;
}

void skipPadding(ByteSource& stream, std::uint64_t size) {
    std::array<std::uint8_t, blockSize> padding{};
    auto bytes = std::span(padding).first(static_cast<std::size_t>((blockSize - size % blockSize) % blockSize));
    readExact(stream, bytes);
    if (!zeros(bytes)) fail("invalid");
}

std::string tarName(ByteView header) {
    const auto name = field(header.first(100));
    const auto prefix = field(header.subspan(345, 155));
    if (prefix.empty()) return std::string(name);
    return std::string(prefix) + '/' + std::string(name);
}

std::string readableName(std::string name) {
    if (mt::utf8ToWide(name)) return name;
    const auto length = MultiByteToWideChar(CP_ACP, 0, name.data(), static_cast<int>(name.size()), nullptr, 0);
    if (length <= 0) fail("invalid");
    std::wstring text(static_cast<std::size_t>(length), L'\0');
    MultiByteToWideChar(CP_ACP, 0, name.data(), static_cast<int>(name.size()), text.data(), length);
    return utf8(text);
}

std::string readText(ByteSource& stream, std::uint64_t size, std::size_t& metadata) {
    if (size > paxLimit || size > metadataLimit - metadata) fail("limit");
    metadata += static_cast<std::size_t>(size);
    formats::Bytes bytes(static_cast<std::size_t>(size));
    readExact(stream, bytes);
    skipPadding(stream, size);
    return std::string(formats::asText(bytes));
}

void parseTar(ByteSource& stream, const Options& options, const ConsumeEntry& consume, Listing& extras) {
    std::array<std::uint8_t, blockSize> header{};
    std::optional<Pax> pax;
    std::optional<std::string> longName;
    std::size_t metadata = 0;
    bool links = false;
    for (;;) {
        checkStop(options);
        readExact(stream, header);
        if (zeros(header)) {
            if (pax || longName) fail("invalid");
            drain(stream);
            if (links) extras.notices.push_back({"archive.notice.links_skipped"});
            return;
        }
        checksum(header);
        const auto headerSize = tarSize(ByteView(header).subspan(124, 12));
        const auto type = header[156];
        if (type == 'x' || type == 'L') {
            if (type == 'x' ? pax.has_value() : longName.has_value()) fail("invalid");
            auto text = readText(stream, headerSize, metadata);
            if (type == 'x') {
                pax = paxFields(text);
                continue;
            }
            text.resize(std::min(text.size(), text.find('\0')));
            if (text.size() > pathLimit) fail("limit");
            longName = std::move(text);
            continue;
        }
        if (type == 'g' || type == 'K') {
            readText(stream, headerSize, metadata);
            continue;
        }
        if (type == 'S') fail("unsupported");
        const bool linked = type != 0 && type != '0' && type != '5' && type != '7';
        auto name = readableName(pax && pax->name ? std::move(*pax->name) : longName ? std::move(*longName) : tarName(header));
        const auto size = pax && pax->size ? *pax->size : headerSize;
        const auto modified = pax && pax->timed ? pax->modified : tarTime(ByteView(header).subspan(136, 12));
        pax.reset();
        longName.reset();
        while (name.starts_with("./")) name.erase(0, 2);
        const bool directory = type == '5' || (!linked && !size && name.ends_with('/'));
        if (linked) {
            links = true;
            continue;
        }
        if (directory && (name.empty() || name == ".")) continue;
        SizedSource payload(stream, directory ? 0 : size);
        consume({std::move(name), directory ? 0 : size, directory, false}, payload, modified);
        if (!directory) skipPadding(stream, size);
    }
}

class Header {
public:
    void text(std::size_t offset, std::size_t width, std::string_view value) {
        std::copy_n(value.begin(), std::min(width, value.size()), bytes_.begin() + static_cast<std::ptrdiff_t>(offset));
    }
    void octal(std::size_t offset, std::size_t width, std::uint64_t value) {
        for (auto at = offset + width - 1; at-- > offset; value >>= 3) bytes_[at] = static_cast<std::uint8_t>('0' + (value & 7));
    }
    ByteView finish() {
        std::fill_n(bytes_.begin() + 148, 8, std::uint8_t{' '});
        std::uint64_t sum = 0;
        for (const auto byte : bytes_) sum += byte;
        octal(148, 7, sum);
        return bytes_;
    }

private:
    std::array<std::uint8_t, blockSize> bytes_{};
};

class TarWriter {
public:
    explicit TarWriter(formats::ByteSink& output) : output_(output) {}

    void add(const Source& source, const Options& options, std::uint64_t& done) {
        auto name = source.entry.name;
        if (source.entry.directory && !name.ends_with('/')) name += '/';
        std::unique_ptr<formats::InputFile> file;
        std::int64_t modified = 0;
        if (!source.entry.directory) {
            file = need(formats::InputFile::open(source.path));
            if (file->size() != source.entry.size) fail("changed");
            modified = std::max<std::int64_t>(need(file->modifiedUnix()), 0);
        }
        constexpr std::uint64_t largest = (std::uint64_t{1} << 33) - 1;
        const auto size = source.entry.size;
        std::string extended;
        const bool plain = std::all_of(name.begin(), name.end(), [](unsigned char c) { return c < 0x80; });
        if (!plain || name.size() > 100) extended += record("path", name);
        if (size > largest) extended += record("size", std::to_string(size));
        if (!extended.empty()) {
            header("PaxHeader", 'x', extended.size(), modified);
            need(output_.write(formats::asBytes(extended)));
            pad(extended.size());
        }
        header(plain ? std::string_view(name) : std::string_view("entry"), source.entry.directory ? '5' : '0', size > largest ? 0 : size, modified);
        if (!file) return;
        std::uint64_t copied = 0;
        while (const auto count = readSome(*file, buffer_)) {
            copied += count;
            if (copied > size) fail("changed");
            need(output_.write(ByteView(buffer_).first(count)));
            report(options, Stage::Write, done + copied);
        }
        if (copied != size) fail("changed");
        done += copied;
        pad(size);
    }

    void finish() {
        const std::array<std::uint8_t, 2 * blockSize> end{};
        need(output_.write(end));
    }

private:
    static std::string record(std::string_view key, std::string_view value) {
        const auto base = key.size() + value.size() + 3;
        auto length = base + 1;
        while (base + std::to_string(length).size() != length) length = base + std::to_string(length).size();
        return std::to_string(length) + ' ' + std::string(key) + '=' + std::string(value) + '\n';
    }

    void header(std::string_view name, char type, std::uint64_t size, std::int64_t modified) {
        Header block;
        block.text(0, 100, name);
        block.octal(100, 8, type == '5' ? 0755 : 0644);
        block.octal(108, 8, 0);
        block.octal(116, 8, 0);
        block.octal(124, 12, size);
        block.octal(136, 12, static_cast<std::uint64_t>(modified));
        block.text(156, 1, {&type, 1});
        block.text(257, 5, "ustar");
        block.text(263, 2, "00");
        need(output_.write(block.finish()));
    }

    void pad(std::uint64_t size) {
        const std::array<std::uint8_t, blockSize> empty{};
        need(output_.write(ByteView(empty).first(static_cast<std::size_t>((blockSize - size % blockSize) % blockSize))));
    }

    formats::ByteSink& output_;
    std::vector<std::uint8_t> buffer_ = std::vector<std::uint8_t>(1u << 18);
};

void writeTar(const std::vector<Source>& sources, formats::ByteSink& output, const Options& options) {
    TarWriter writer(output);
    std::uint64_t done = 0;
    for (const auto& source : sources) {
        checkStop(options);
        writer.add(source, options, done);
    }
    writer.finish();
}

std::wstring filter(Format format) {
    switch (format) {
    case Format::Bzip2: return L"-j";
    case Format::Xz: return L"-J";
    case Format::Zstd: return L"--zstd";
    default: return {};
    }
}

}

void readTar(const LockedInput& input, Format format, const Options& options, const ConsumeEntry& consume, Listing& extras) {
    if (format == Format::Tar || format == Format::Gzip) {
        auto file = need(formats::InputFile::open(input.path));
        if (format == Format::Tar) return parseTar(*file, options, consume, extras);
        formats::InflateSource unpacked(*file, {unpackedLimit(input.size, options.limits), formats::DeflateFormat::Gzip, options.stop});
        return parseTar(unpacked, options, consume, extras);
    }
    const bool packed = format == Format::Bzip2 || format == Format::Xz || format == Format::Zstd;
    if (packed && !options.sevenZip.empty()) {
        Process process(sevenZipTool(options), {L"x", L"-so", L"-bd", L"--", input.path.native()}, {}, {}, options);
        return parseTar(process, options, consume, extras);
    }
    Process process(systemTar(), {L"-c", L"-b", L"1", L"--format=pax", L"-f", L"-", L"@" + input.path.native()}, {}, {}, options);
    parseTar(process, options, consume, extras);
}

void createTar(Format format, const std::vector<Source>& sources, const fs::path& output, const Options& options) {
    const auto compression = filter(format);
    if (compression.empty()) {
        auto file = need(formats::OutputFile::create(output));
        if (format == Format::Tar) {
            writeTar(sources, *file, options);
        } else {
            formats::DeflateSink packed(*file, {formats::DeflateFormat::Gzip, formats::DeflateLevel::Good, {}, options.stop});
            writeTar(sources, packed, options);
            need(packed.finish());
        }
        need(file->commit());
        return;
    }
    const TempDirectory temp(output.parent_path().parent_path());
    const auto plain = temp.path() / L"files.tar";
    auto file = need(formats::OutputFile::create(plain));
    writeTar(sources, *file, options);
    need(file->commit());
    Process process(systemTar(), {L"-c", compression, L"--format=raw", L"-f", output.native(), plain.filename().native()}, temp.path(), {}, options,
        watchOutput(output.parent_path(), output.filename(), false, options));
    process.finish();
}

void createSystemSevenZip(const fs::path& directory, const std::vector<fs::path>& names, const fs::path& output, const Options& options) {
    std::vector<std::wstring> arguments{L"-c", L"-f", output.native(), L"--format=7zip", L"--"};
    for (const auto& name : names) arguments.push_back(name.native());
    Process process(systemTar(), arguments, directory, {}, options, watchOutput(output.parent_path(), output.filename(), false, options));
    process.finish();
}

bool gzipHoldsTar(const LockedInput& input, const Options& options) {
    auto file = need(formats::InputFile::open(input.path));
    formats::InflateSource inflate(*file, {unpackedLimit(input.size, options.limits), formats::DeflateFormat::Gzip, options.stop});
    std::array<std::uint8_t, blockSize> header{};
    std::size_t filled = 0;
    while (filled < header.size()) {
        const auto count = readSome(inflate, std::span(header).subspan(filled));
        if (!count) break;
        filled += count;
    }
    return filled == header.size() && field(ByteView(header).subspan(257, 6)).starts_with("ustar");
}

void readGzip(const LockedInput& input, const Options& options, const ConsumeEntry& consume) {
    const formats::InflateOptions settings{unpackedLimit(input.size, options.limits), formats::DeflateFormat::Gzip, options.stop};
    std::uint64_t size = 0;
    std::optional<std::int64_t> modified;
    {
        auto file = need(formats::InputFile::open(input.path));
        formats::InflateSource inflate(*file, settings);
        std::vector<std::uint8_t> buffer(1u << 16);
        while (const auto count = readSome(inflate, buffer)) {
            size += count;
            report(options, Stage::Scan, size);
        }
        const auto time = inflate.gzipHeader().modifiedUnix;
        if (time > 0 && time <= latestTime) modified = time;
    }
    auto file = need(formats::InputFile::open(input.path));
    formats::InflateSource inflate(*file, settings);
    SizedSource payload(inflate, size, true);
    consume({utf8(archiveStem(input.path, options.limits).generic_wstring()), size, false, false}, payload, modified);
}

}
