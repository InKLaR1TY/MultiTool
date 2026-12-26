#include "common.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>

namespace mt::files {
namespace {

using Bytes = std::span<const std::uint8_t>;

struct Tiff {
    Bytes data;
    bool big = false;

    std::uint32_t number(std::size_t offset, std::size_t size) const {
        if (offset > data.size() || data.size() - offset < size) return 0;
        std::uint32_t value = 0;
        for (std::size_t i = 0; i < size; ++i) value |= static_cast<std::uint32_t>(data[offset + i]) << (big ? 8 * (size - 1 - i) : 8 * i);
        return value;
    }

    std::size_t find(std::size_t folder, std::uint32_t tag) const {
        const auto count = number(folder, 2);
        for (std::uint32_t i = 0; i < count; ++i) if (number(folder + 2 + 12 * i, 2) == tag) return folder + 2 + 12 * i;
        return 0;
    }

    std::string date(std::size_t folder, std::uint32_t tag) const {
        const auto entry = folder ? find(folder, tag) : 0;
        if (!entry || number(entry + 4, 4) < 19) return {};
        const auto offset = number(entry + 8, 4);
        if (offset > data.size() || data.size() - offset < 19) return {};
        int year = 0, month = 0, day = 0, hour = 0, minute = 0, second = 0;
        const std::string text(reinterpret_cast<const char*>(data.data() + offset), 19);
        if (sscanf_s(text.c_str(), "%4d:%2d:%2d %2d:%2d:%2d", &year, &month, &day, &hour, &minute, &second) != 6) return {};
        if (year < 1900 || month < 1 || month > 12 || day < 1 || day > 31 || hour < 0 || hour > 23 || minute < 0 || minute > 59 || second < 0 || second > 59) return {};
        char result[32];
        std::snprintf(result, sizeof(result), "%04d-%02d-%02dT%02d:%02d:%02d", year, month, day, hour, minute, second);
        return result;
    }
};

std::string fromTiff(Bytes data) {
    if (data.size() < 8 || (std::memcmp(data.data(), "II", 2) && std::memcmp(data.data(), "MM", 2))) return {};
    const Tiff tiff{data, data[0] == 'M'};
    const auto first = tiff.number(4, 4);
    if (!first) return {};
    const auto link = tiff.find(first, 0x8769);
    const auto details = link ? tiff.number(link + 8, 4) : 0;
    for (const auto tag : {0x9003u, 0x9004u}) if (auto date = tiff.date(details, tag); !date.empty()) return date;
    return tiff.date(first, 0x0132);
}

std::string fromJpeg(Bytes data) {
    for (std::size_t at = 2; at + 4 <= data.size() && data[at] == 0xFF;) {
        const auto marker = data[at + 1];
        if (marker == 0xFF) {
            ++at;
            continue;
        }
        const std::size_t length = data[at + 2] << 8 | data[at + 3];
        if (marker == 0xDA || marker == 0xD9 || length < 2) break;
        const auto body = data.subspan(at + 4, std::min(length - 2, data.size() - at - 4));
        if (marker == 0xE1 && body.size() > 6 && !std::memcmp(body.data(), "Exif\0\0", 6)) return fromTiff(body.subspan(6));
        at += 2 + length;
    }
    return {};
}

std::string searched(Bytes data) {
    constexpr std::array<std::string_view, 2> marks{std::string_view("II*\0", 4), std::string_view("MM\0*", 4)};
    const std::string_view text(reinterpret_cast<const char*>(data.data()), data.size());
    for (const auto mark : marks)
        for (auto at = text.find(mark); at != text.npos; at = text.find(mark, at + 1))
            if (auto date = fromTiff(data.subspan(at)); !date.empty()) return date;
    return {};
}

std::uint64_t bigNumber(Bytes data, std::size_t offset, std::size_t size) {
    std::uint64_t value = 0;
    for (std::size_t i = 0; i < size && offset + i < data.size(); ++i) value = value << 8 | data[offset + i];
    return value;
}

std::string fromMovie(HANDLE file, const std::wstring& path) {
    const auto total = sizeOf(file, path);
    const auto read = [&](std::uint64_t at, std::span<std::uint8_t> buffer) {
        LARGE_INTEGER position{};
        position.QuadPart = static_cast<LONGLONG>(at);
        return SetFilePointerEx(file, position, nullptr, FILE_BEGIN) ? readSome(file, buffer, path) : 0;
    };
    std::uint64_t at = 0, end = total;
    for (int guard = 0; guard < 1000 && at + 8 <= end; ++guard) {
        std::array<std::uint8_t, 40> head{};
        if (read(at, head) < 16) return {};
        auto size = bigNumber(head, 0, 4);
        std::uint64_t start = 8;
        if (size == 1) size = bigNumber(head, 8, 8), start = 16;
        if (!size) size = end - at;
        if (size < start || size > end - at) return {};
        const std::string_view kind(reinterpret_cast<const char*>(head.data() + 4), 4);
        if (kind == "moov") {
            end = at + size;
            at += start;
            continue;
        }
        if (kind == "mvhd") {
            const auto seconds = head[start] == 1 ? bigNumber(head, start + 4, 8) : bigNumber(head, start + 4, 4);
            constexpr std::uint64_t until1970 = 2082844800;
            if (seconds <= until1970) return {};
            const auto ticks = ticksFrom(static_cast<std::int64_t>(std::min<std::uint64_t>(seconds - until1970, 1ULL << 33)) * 1000);
            const FILETIME time{static_cast<DWORD>(ticks), static_cast<DWORD>(ticks >> 32)};
            SYSTEMTIME parts{};
            if (!FileTimeToSystemTime(&time, &parts)) return {};
            char result[32];
            std::snprintf(result, sizeof(result), "%04d-%02d-%02dT%02d:%02d:%02dZ", parts.wYear, parts.wMonth, parts.wDay, parts.wHour, parts.wMinute, parts.wSecond);
            return result;
        }
        at += size;
    }
    return {};
}

}

std::string shotDate(const std::wstring& path) {
    const auto name = folded(nameOf(path));
    const auto dot = name.rfind(L'.');
    const auto extension = dot == name.npos ? std::wstring() : name.substr(dot + 1);
    const auto any = [&](std::initializer_list<std::wstring_view> list) { return std::ranges::find(list, extension) != list.end(); };
    const bool jpeg = any({L"JPG", L"JPEG", L"JPE", L"JFIF"}), tiff = any({L"TIF", L"TIFF", L"DNG", L"CR2", L"NEF", L"ARW", L"ORF", L"PEF", L"SRW", L"RW2"});
    const bool other = any({L"HEIC", L"HEIF", L"AVIF", L"PNG", L"WEBP", L"CR3", L"RAF"}), movie = any({L"MP4", L"MOV", L"M4V", L"3GP"});
    if (!jpeg && !tiff && !other && !movie) return {};
    try {
        const auto file = openForReading(path);
        if (movie) return fromMovie(file.get(), path);
        std::vector<std::uint8_t> data(static_cast<std::size_t>(std::min<std::uint64_t>(sizeOf(file.get(), path), jpeg ? 512 * 1024 : 4 * 1024 * 1024)));
        data.resize(readSome(file.get(), data, path));
        if (jpeg) return data.size() > 4 && data[0] == 0xFF && data[1] == 0xD8 ? fromJpeg(data) : std::string();
        auto date = tiff ? fromTiff(data) : std::string();
        return date.empty() ? searched(data) : date;
    } catch (const web::ToolError&) {
        return {};
    }
}

}
