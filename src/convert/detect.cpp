#include "formats.h"

#include <array>
#include <algorithm>
#include <fstream>

namespace mt {
namespace {

unsigned byte(std::string_view data, std::size_t offset) {
    return static_cast<unsigned char>(data[offset]);
}

std::uint64_t bigEndian(std::string_view data) {
    std::uint64_t value = 0;
    for (unsigned char ch : data) value = (value << 8) | ch;
    return value;
}

std::string isoFormat(std::string_view data) {
    const auto size = bigEndian(data.substr(0, 4));
    if (size < 16) return {};
    const auto brand = data.substr(8, 4);
    if (brand == "qt  ") return "mov";
    if (brand == "M4A " || brand == "M4B ") return "m4a";
    constexpr std::string_view brands[] = {"isom", "iso2", "iso4", "iso5", "iso6", "iso8", "iso9",
        "mp41", "mp42", "avc1", "dash", "M4V ", "MSNV"};
    bool supported = false;
    for (std::size_t i = 8; i + 4 <= std::min<std::size_t>(data.size(), size); i += 4) {
        if (i == 12) continue;
        const auto compatible = data.substr(i, 4);
        if (compatible == "avif" || compatible == "avis" || compatible == "heic" || compatible == "heix" ||
            compatible == "mif1" || compatible == "msf1") return {};
        supported = supported || std::ranges::find(brands, compatible) != std::end(brands);
    }
    return supported ? "mp4" : "";
}

struct Box {
    std::array<char, 4> type;
    std::uint64_t data;
    std::uint64_t end;

    bool is(std::string_view id) const { return std::string_view(type.data(), type.size()) == id; }
};

std::optional<Box> readBox(std::ifstream& stream, std::uint64_t offset, std::uint64_t limit) {
    if (limit - offset < 8) return std::nullopt;
    std::array<char, 8> header{};
    stream.clear();
    stream.seekg(static_cast<std::streamoff>(offset));
    if (!stream.read(header.data(), static_cast<std::streamsize>(header.size()))) return std::nullopt;
    auto size = bigEndian(std::string_view(header.data(), 4));
    Box box{{header[4], header[5], header[6], header[7]}, offset + 8, limit};
    if (size == 0) return box;
    if (size == 1) {
        if (limit - offset < 16 || !stream.read(header.data(), static_cast<std::streamsize>(header.size())))
            return std::nullopt;
        size = bigEndian(std::string_view(header.data(), header.size()));
        box.data += 8;
    }
    if (size < box.data - offset || size > limit - offset) return std::nullopt;
    box.end = offset + size;
    return box;
}

std::optional<Box> findBox(std::ifstream& stream, std::uint64_t offset, std::uint64_t limit, std::string_view id) {
    for (unsigned scanned = 0; scanned < 4096 && offset < limit; ++scanned) {
        const auto box = readBox(stream, offset, limit);
        if (!box || box->is(id)) return box;
        offset = box->end;
    }
    return std::nullopt;
}

std::string classifyIso(std::ifstream& stream, std::string format) {
    stream.clear();
    stream.seekg(0, std::ios::end);
    const auto size = static_cast<std::streamoff>(stream.tellg());
    if (size < 0) return format;
    const auto movie = findBox(stream, 0, static_cast<std::uint64_t>(size), "moov");
    if (!movie) return format;
    if (format.empty()) return "mov";

    bool audio = false;
    auto offset = movie->data;
    for (unsigned scanned = 0; scanned < 512 && offset < movie->end; ++scanned) {
        const auto track = findBox(stream, offset, movie->end, "trak");
        if (!track) break;
        offset = track->end;
        const auto media = findBox(stream, track->data, track->end, "mdia");
        if (!media) continue;
        const auto handler = findBox(stream, media->data, media->end, "hdlr");
        if (!handler || handler->end - handler->data < 12) continue;
        stream.seekg(static_cast<std::streamoff>(handler->data + 8));
        std::array<char, 4> name{};
        if (!stream.read(name.data(), static_cast<std::streamsize>(name.size()))) continue;
        const std::string_view type(name.data(), name.size());
        if (type == "vide") return format;
        if (type == "soun") audio = true;
    }
    return audio ? "m4a" : format;
}

std::string ebmlFormat(std::string_view data) {
    const auto type = data.find("\x42\x82", 5);
    if (type == std::string_view::npos || type + 3 > data.size()) return {};
    if (data.substr(type + 2, 5) == "\x84webm") return "webm";
    if (data.substr(type + 2, 9) == "\x88matroska") return "mkv";
    return {};
}

std::size_t mp3FrameLength(std::string_view data) {
    if (data.size() < 4 || byte(data, 0) != 0xff || (byte(data, 1) & 0xe6) != 0xe2 || (byte(data, 1) & 0x18) == 0x08)
        return 0;
    constexpr unsigned firstVersion[] = {32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320};
    constexpr unsigned laterVersions[] = {8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160};
    constexpr unsigned rates[] = {44100, 48000, 32000};
    const unsigned version = (byte(data, 1) >> 3) & 3;
    const unsigned bitrate = byte(data, 2) >> 4;
    const unsigned rate = (byte(data, 2) >> 2) & 3;
    if (bitrate == 0 || bitrate == 15 || rate == 3) return 0;
    const bool first = version == 3;
    const unsigned frequency = rates[rate] / (first ? 1 : version == 2 ? 2 : 4);
    const unsigned kilobits = (first ? firstVersion : laterVersions)[bitrate - 1];
    return (first ? 144000U : 72000U) * kilobits / frequency + ((byte(data, 2) >> 1) & 1);
}

bool hasMp3Frames(std::ifstream& stream, std::streamoff offset) {
    std::string window(128 * 1024, '\0');
    stream.clear();
    stream.seekg(offset);
    stream.read(window.data(), static_cast<std::streamsize>(window.size()));
    const std::string_view data(window.data(), static_cast<std::size_t>(stream.gcount()));
    for (std::size_t at = data.find('\xff'); at != std::string_view::npos; at = data.find('\xff', at + 1)) {
        const auto length = mp3FrameLength(data.substr(at));
        if (!length) continue;
        if (at + length == data.size() || (at + length < data.size() && mp3FrameLength(data.substr(at + length)))) return true;
    }
    return false;
}

std::string namedFormat(const std::filesystem::path& file, std::string_view data) {
    const auto id = convert::formatByExtension(file);
    const auto* format = convert::findFormat(id);
    if (!format || convert::isMedia(*format)) return {};
    const bool compound = data.starts_with("\xD0\xCF\x11\xE0\xA1\xB1\x1A\xE1");
    if (id == "doc" && data.starts_with("PK\x03\x04")) return "docx";
    if (id == "doc" || id == "ppt") return compound ? std::string(id) : "";
    if (compound && (id.starts_with("do") || id.starts_with("pp") || id.starts_with("xl"))) return std::string(id);
    constexpr std::string_view packed[] = {"docx", "docm", "dotx", "pptx", "pptm", "odp", "xlsx", "xlsm", "ods", "epub", "3mf"};
    if (std::ranges::find(packed, id) != std::end(packed)) return data.starts_with("PK\x03\x04") ? std::string(id) : "";
    if (id == "sqlite") return data.starts_with(std::string_view("SQLite format 3\0", 16)) ? "sqlite" : "";
    if (id == "pdf") return data.find("%PDF-") < 1024 ? "pdf" : "";
    if (id == "fb2" && data.starts_with("PK\x03\x04")) return "fb2";
    if (id == "glb") return data.starts_with("glTF") ? "glb" : "";
    constexpr std::pair<std::string_view, std::string_view> signatures[] = {{"7z", "7z\xBC\xAF\x27\x1C"}, {"rar", "Rar!\x1A\x07"}, {"tgz", "\x1F\x8B"},
        {"txz", std::string_view("\xFD" "7zXZ\0", 6)}, {"tbz2", "BZh"}, {"tzst", "\x28\xB5\x2F\xFD"}, {"otf", "OTTO"}, {"woff", "wOFF"},
        {"ttf", std::string_view("\0\1\0\0", 4)}, {"rtf", "{\\rtf"}, {"psd", "8BPS"}, {"dds", "DDS "}, {"exr", "\x76\x2F\x31\x01"},
        {"cr2", std::string_view("II*\0", 4)}, {"jp2", std::string_view("\0\0\0\x0CjP  ", 8)}};
    if (id == "nef" || id == "arw" || id == "dng") return data.starts_with(std::string_view("II*\0", 4)) || data.starts_with(std::string_view("MM\0*", 4)) ? std::string(id) : "";
    if (id == "jxl") return data.starts_with("\xFF\x0A") || data.starts_with(std::string_view("\0\0\0\x0CJXL ", 8)) ? "jxl" : "";
    if (id == "heic" || id == "avif") return data.size() >= 12 && data.substr(4, 4) == "ftyp" ? std::string(id) : "";
    if (id == "tga") return data.size() >= 18 && !data.starts_with("\x89PNG") && !data.starts_with("\xFF\xD8") ? "tga" : "";
    if (id == "svg") return data.find("<svg") != std::string_view::npos || data.starts_with("<?xml") ? "svg" : "";
    if (id == "ttf" && data.starts_with("true")) return "ttf";
    if (id == "ttf" && data.starts_with("OTTO")) return "otf";
    if (const auto* known = std::ranges::find(signatures, id, &std::pair<std::string_view, std::string_view>::first); known != std::end(signatures))
        return data.starts_with(known->second) ? std::string(id) : "";
    if (id == "zip") return data.starts_with("PK\x03\x04") || data.starts_with("PK\x05\x06") ? "zip" : "";
    if (id == "odt" && data.starts_with("PK\x03\x04")) return "odt";
    if (id == "tar" || id == "iso") return data.size() >= 512 ? std::string(id) : "";
    if (id == "stl" || id == "ply") return std::string(id);
    const bool wide = data.starts_with("\xff\xfe") || data.starts_with("\xfe\xff");
    return wide || data.find('\0') == std::string_view::npos ? std::string(id) : "";
}

}

std::string detectFormat(const std::filesystem::path& path) {
    const auto file = extendedPath(path);
    std::error_code error;
    if (!std::filesystem::is_regular_file(file, error)) return {};
    std::ifstream stream(file, std::ios::binary);
    std::array<char, 4096> buffer{};
    stream.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
    const std::string_view data(buffer.data(), static_cast<std::size_t>(stream.gcount()));
    if (auto named = namedFormat(path, data); !named.empty()) return named;
    if (data.starts_with("\x89PNG\r\n\x1a\n")) return "png";
    if (data.starts_with("\xff\xd8\xff")) return "jpg";
    if (data.starts_with("BM")) return "bmp";
    if (data.starts_with("GIF87a") || data.starts_with("GIF89a")) return "gif";
    if (data.starts_with(std::string_view("II*\0", 4)) || data.starts_with(std::string_view("MM\0*", 4))) return "tiff";
    if (data.starts_with(std::string_view("\0\0\1\0", 4))) return "ico";
    if (data.starts_with("fLaC")) return "flac";
    if (data.starts_with("OggS")) return "ogg";
    if (data.starts_with("\x1a\x45\xdf\xa3")) return ebmlFormat(data);
    if (data.size() >= 12 && data.starts_with("RIFF")) {
        const auto type = data.substr(8, 4);
        if (type == "AVI ") return "avi";
        if (type == "WAVE") return "wav";
        if (type == "WEBP") return "webp";
    }
    if (data.size() >= 12 && (data.starts_with("RF64") || data.starts_with("BW64")) && data.substr(8, 4) == "WAVE")
        return "wav";
    if (data.size() >= 8) {
        const auto atom = data.substr(4, 4);
        if (atom == "ftyp" && data.size() >= 16) {
            auto format = isoFormat(data);
            return format == "mp4" ? classifyIso(stream, std::move(format)) : format;
        }
        if (atom == "moov" || atom == "mdat" || atom == "wide" || atom == "free") return classifyIso(stream, {});
    }
    if (data.size() >= 10 && data.starts_with("ID3")) {
        std::size_t size = 0;
        for (std::size_t i = 6; i < 10; ++i) {
            if (byte(data, i) >= 128) return {};
            size = (size << 7) | byte(data, i);
        }
        const auto offset = static_cast<std::streamoff>(10 + size + ((byte(data, 5) & 0x10) ? 10 : 0));
        return hasMp3Frames(stream, offset) ? "mp3" : "";
    }
    const bool padded = data.starts_with(std::string_view("\0\0\0\0", 4));
    return mp3FrameLength(data) || (padded && hasMp3Frames(stream, 0)) ? "mp3" : "";
}

}
