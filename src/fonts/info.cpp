#include "detail.h"

#include <Windows.h>

#include <array>

namespace mt::fonts::detail {
namespace {

std::string decodeName(ByteView bytes, bool mac) {
    std::wstring text;
    if (mac) {
        if (bytes.empty()) return {};
        const auto size = static_cast<int>(bytes.size());
        text.resize(bytes.size());
        const auto count = MultiByteToWideChar(10000, 0, reinterpret_cast<const char*>(bytes.data()),
            size, text.data(), size);
        if (!count) return {};
        text.resize(static_cast<std::size_t>(count));
    } else {
        require(bytes.size() % 2 == 0);
        text.reserve(bytes.size() / 2);
        for (std::size_t i = 0; i < bytes.size(); i += 2) text.push_back(static_cast<wchar_t>(u16(bytes, i)));
    }
    if (text.empty() || std::ranges::any_of(text, [](auto ch) { return ch < 32 || (ch >= 127 && ch < 160); })) return {};
    const auto size = static_cast<int>(text.size());
    const auto count = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(), size, nullptr, 0, nullptr, nullptr);
    if (!count) return {};
    std::string result(static_cast<std::size_t>(count), '\0');
    WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(), size, result.data(), count, nullptr, nullptr);
    return result;
}

struct NameChoice {
    std::string* value;
    int score;
};

std::optional<std::size_t> nameSlot(std::uint16_t name) {
    switch (name) {
    case 1: case 16: return 0;
    case 2: case 17: return 1;
    case 4: return 2;
    default: return std::nullopt;
    }
}

int languageIndex(std::string_view language) {
    if (language == "ru" || language.starts_with("ru-")) return 1;
    if (language == "en" || language.starts_with("en-")) return 0;
    return -1;
}

void names(ByteView table, Info& info, Work& work) {
    if (table.empty()) return;
    const auto version = u16(table, 0);
    const auto count = u16(table, 2);
    const auto storage = u16(table, 4);
    require(version <= 1 && storage >= 6 + count * 12u && storage <= table.size());
    const auto end = 6 + count * 12u;
    std::vector<int> languages;
    if (version == 1) {
        const auto tags = u16(table, end);
        require(end + 2 + tags * 4u <= storage);
        for (std::size_t i = 0; i < tags; ++i) {
            const auto length = u16(table, end + 2 + i * 4);
            const auto offset = u16(table, end + 4 + i * 4);
            require(length <= 256, Error::limit);
            auto language = decodeName(slice(table, storage + offset, length), false);
            for (auto& ch : language) if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch + ('a' - 'A'));
            languages.push_back(languageIndex(language));
        }
    }
    std::array<std::array<NameChoice, 3>, 2> choices{{
        {{{&info.en.family, 0}, {&info.en.subfamily, 0}, {&info.en.full, 0}}},
        {{{&info.ru.family, 0}, {&info.ru.subfamily, 0}, {&info.ru.full, 0}}}
    }};
    for (std::size_t i = 0; i < count; ++i) {
        work.stop();
        const auto at = 6 + i * 12;
        const auto platform = u16(table, at);
        const auto encoding = u16(table, at + 2);
        const auto language = u16(table, at + 4);
        const auto name = u16(table, at + 6);
        const auto slot = nameSlot(name);
        const auto bytes = slice(table, storage + u16(table, at + 10), u16(table, at + 8));
        if (!slot) continue;
        const bool mac = platform == 1 && encoding == 0;
        const bool windows = platform == 3 && (encoding == 1 || encoding == 10 || encoding == 0);
        if (!mac && !windows && platform != 0) continue;
        int index = -1;
        int rank = 2;
        if (language >= 0x8000) {
            require(language - 0x8000u < languages.size());
            index = languages[language - 0x8000u];
        } else if (windows) {
            if ((language & 0x3ff) == 0x19) index = 1;
            if ((language & 0x3ff) == 9) index = 0;
            if (language == 0x409 || language == 0x419) rank = 3;
        } else if (!language) {
            index = 0;
            if (!mac) rank = 1;
        }
        if (index < 0) continue;
        const auto score = rank + (name >= 16 ? 4 : 0);
        auto& choice = choices[static_cast<std::size_t>(index)][*slot];
        if (score <= choice.score || bytes.size() > 4096) continue;
        auto decoded = decodeName(bytes, mac);
        if (!decoded.empty()) {
            *choice.value = std::move(decoded);
            choice.score = score;
        }
    }
}

constexpr std::array<std::pair<std::uint32_t, std::uint32_t>, 6> ranges{{
    {0x400, 0x52f}, {0x1c80, 0x1c8f}, {0x2de0, 0x2dff}, {0xa640, 0xa69f},
    {0xfe2e, 0xfe2f}, {0x1e030, 0x1e08f}
}};

std::uint32_t glyph(ByteView table, std::uint16_t format, std::uint32_t cp) {
    if (format == 0) return cp < 256 ? table[6 + cp] : 0;
    if (format == 6 || format == 10) {
        const std::uint32_t start = format == 6 ? u16(table, 6) : u32(table, 12);
        const std::uint32_t count = format == 6 ? u16(table, 8) : u32(table, 16);
        const std::size_t header = format == 6 ? 10 : 20;
        return cp >= start && cp - start < count ? u16(table, header + 2 * (cp - start)) : 0;
    }
    std::size_t first = 0;
    std::size_t last = format == 4 ? u16(table, 6) / 2u : u32(table, 12);
    const auto count = last;
    while (first < last) {
        const auto middle = first + (last - first) / 2;
        const auto end = format == 4 ? u16(table, 14 + 2 * middle) : u32(table, 20 + 12 * middle);
        if (end < cp) first = middle + 1;
        else last = middle;
    }
    if (first == count) return 0;
    if (format == 4) {
        const std::uint32_t begin = u16(table, 16 + 2 * (count + first));
        if (cp < begin) return 0;
        const auto delta = u16(table, 16 + 2 * (2 * count + first));
        const auto offset = 16 + 2 * (3 * count + first);
        const auto relative = u16(table, offset);
        if (relative == 0) return (cp + delta) & 0xffff;
        const auto index = u16(table, offset + relative + 2 * (cp - begin));
        return index ? (index + delta) & 0xffff : 0;
    }
    const auto start = u32(table, 16 + 12 * first);
    if (cp < start) return 0;
    const auto index = u32(table, 24 + 12 * first);
    return format == 12 ? index + cp - start : index;
}

void validateCmap(ByteView table, std::uint16_t format, std::uint16_t glyphs, Work& work) {
    if (format == 0) require(table.size() == 262);
    if (format == 6 || format == 10) {
        const auto count = format == 6 ? u16(table, 8) : u32(table, 16);
        require(table.size() == (format == 6 ? 10u : 20u) + 2ull * count);
        const auto start = format == 6 ? u16(table, 6) : u32(table, 12);
        require(start + std::uint64_t{count} <= (format == 6 ? 0x10000 : 0x110000));
    }
    if (format == 4) {
        const auto doubled = u16(table, 6);
        const auto count = doubled / 2u;
        require(count && doubled % 2 == 0 && table.size() >= 16 + 8 * count);
        std::uint32_t previous = 0;
        for (std::size_t i = 0; i < count; ++i) {
            const std::uint32_t end = u16(table, 14 + 2 * i);
            const std::uint32_t start = u16(table, 16 + 2 * (count + i));
            const auto at = 16 + 2 * (3 * count + i);
            const auto offset = u16(table, at);
            require(start >= previous && end >= start && offset % 2 == 0);
            if (offset) {
                require(at + offset >= 16 + 8 * count);
                slice(table, at + offset, 2u * (end - start + 1));
            }
            previous = end + 1u;
        }
        require(previous == 0x10000);
    }
    if (format == 12 || format == 13) {
        const auto count = u32(table, 12);
        require(table.size() == 16 + 12ull * count);
        std::uint32_t previous = 0;
        for (std::size_t i = 0; i < count; ++i) {
            if ((i & 4095) == 0) work.stop();
            const auto start = u32(table, 16 + 12 * i);
            const auto end = u32(table, 20 + 12 * i);
            const auto index = u32(table, 24 + 12 * i);
            require(start >= previous && end >= start && end <= 0x10ffff);
            require(index + (format == 12 ? std::uint64_t{end - start} : 0) < glyphs);
            previous = end + 1;
        }
    }
}

void coverage(ByteView cmap, Info& info, Work& work) {
    if (cmap.empty()) return;
    require(u16(cmap, 0) == 0);
    const auto count = u16(cmap, 2);
    const auto end = 4 + count * 8u;
    slice(cmap, 0, end);
    ByteView selected;
    std::uint16_t format = 0;
    int rank = 0;
    for (std::size_t i = 0; i < count; ++i) {
        work.stop();
        const auto at = 4 + i * 8;
        const auto platform = u16(cmap, at);
        const auto encoding = u16(cmap, at + 2);
        const auto offset = u32(cmap, at + 4);
        require(offset >= end);
        const auto kind = u16(cmap, offset);
        if (platform != 0 && !(platform == 3 && (encoding == 1 || encoding == 10))) continue;
        int score = 0;
        switch (kind) {
        case 12: score = 6; break;
        case 13: score = 5; break;
        case 10: score = 4; break;
        case 4: score = 3; break;
        case 6: score = 2; break;
        case 0: score = 1; break;
        default: continue;
        }
        score = score * 2 + (platform == 3 ? 1 : 0);
        if (score <= rank) continue;
        const auto length = kind >= 10 ? u32(cmap, offset + 4u) : u16(cmap, offset + 2u);
        selected = slice(cmap, offset, length);
        format = kind;
        rank = score;
    }
    if (!rank) {
        work.notices.push_back({"notice.fonts.cmap_unsupported"});
        return;
    }
    validateCmap(selected, format, info.glyphCount, work);
    for (const auto& [start, endPoint] : ranges) {
        for (auto cp = start; cp <= endPoint; ++cp) {
            const auto index = glyph(selected, format, cp);
            require(index < info.glyphCount);
            if (!index) continue;
            ++info.cyrillicCodepoints;
            if ((cp >= 0x410 && cp <= 0x44f) || cp == 0x401 || cp == 0x451) ++info.russianLetters;
        }
    }
}

}

void embedding(const Face& face, Work& work) {
    const auto table = face.table("OS/2");
    if (!table.empty()) work.notices.push_back({"notice.fonts.embedding", u16(table, 8)});
    else work.notices.push_back({"notice.fonts.embedding_unknown"});
}

Info describe(const Face& face, Work& work) {
    Info info;
    info.outlines = face.format();
    info.faceCount = face.count;
    info.glyphCount = u16(face.table("maxp"), 4);
    const auto permissions = face.table("OS/2");
    if (!permissions.empty()) info.embeddingBits = u16(permissions, 8);
    names(face.table("name"), info, work);
    coverage(face.table("cmap"), info, work);
    return info;
}

}
