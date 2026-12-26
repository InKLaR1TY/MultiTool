#include "detail.h"

#include <bit>
#include <tuple>

namespace mt::fonts::detail {

ByteView slice(ByteView data, std::size_t offset, std::size_t length) {
    require(offset <= data.size() && length <= data.size() - offset);
    return data.subspan(offset, length);
}

std::uint16_t u16(ByteView data, std::size_t offset) {
    const auto part = slice(data, offset, 2);
    return static_cast<std::uint16_t>((part[0] << 8) | part[1]);
}

std::uint32_t u32(ByteView data, std::size_t offset) {
    const auto part = slice(data, offset, 4);
    std::uint32_t value = 0;
    for (const auto byte : part) value = (value << 8) | byte;
    return value;
}

void put16(Bytes& data, std::size_t offset, std::uint16_t value) {
    data[offset] = static_cast<std::uint8_t>(value >> 8);
    data[offset + 1] = static_cast<std::uint8_t>(value);
}

void put32(Bytes& data, std::size_t offset, std::uint32_t value) {
    for (std::size_t i = 4; i > 0; --i) {
        data[offset + i - 1] = static_cast<std::uint8_t>(value);
        value >>= 8;
    }
}

namespace {

constexpr auto headTag = tag("head");
constexpr auto dsigTag = tag("DSIG");
constexpr std::uint32_t adjustment = 0xb1b0afba;

struct Range {
    std::size_t begin;
    std::size_t end;
};

Range range(ByteView file, std::size_t offset, std::size_t length, bool padded) {
    require(offset % 4 == 0);
    slice(file, offset, length);
    if (padded) {
        const auto padding = slice(file, offset + length, pad(length) - length);
        require(std::ranges::all_of(padding, [](auto byte) { return byte == 0; }));
        length = pad(length);
    }
    return {offset, offset + length};
}

void disjoint(std::vector<Range>& ranges) {
    std::ranges::sort(ranges, {}, &Range::begin);
    std::size_t end = 0;
    for (const auto& item : ranges) {
        if (item.begin == item.end) continue;
        require(item.begin >= end);
        end = item.end;
    }
}

std::uint32_t checksum(ByteView data, bool head, Work& work) {
    std::uint32_t total = 0;
    const auto aligned = data.size() & ~std::size_t{3};
    for (std::size_t i = 0; i < aligned; i += 4) {
        if ((i & 65535) == 0) work.stop();
        if (!head || i != 8) {
            total += (std::uint32_t{data[i]} << 24) | (std::uint32_t{data[i + 1]} << 16) |
                (std::uint32_t{data[i + 2]} << 8) | data[i + 3];
        }
    }
    for (std::size_t i = aligned; i < data.size(); ++i) {
        total += std::uint32_t{data[i]} << (24 - (i - aligned) * 8);
    }
    return total;
}

void flavor(Face& face, std::uint32_t value) {
    require(value == 0x10000 || value == tag("OTTO"), Error::unsupported);
    face.flavor = value;
}

struct Search {
    std::uint16_t range;
    std::uint16_t selector;
    std::uint16_t shift;
};

Search search(std::uint16_t count) {
    require(count != 0);
    require(count <= maxTables, Error::limit);
    const auto selector = std::bit_width(count) - 1;
    const auto range = 16u << selector;
    return {static_cast<std::uint16_t>(range), static_cast<std::uint16_t>(selector),
        static_cast<std::uint16_t>(count * 16u - range)};
}

struct Record {
    std::uint32_t name;
    std::uint32_t sum;
    std::uint32_t offset;
    std::uint32_t length;
    std::uint32_t packed;
};

struct Directory {
    Face face;
    std::vector<Range> regions;
    std::vector<Record> records;

    void add(ByteView data, Record record) {
        require(records.empty() || records.back().name < record.name);
        regions.push_back(range(data, record.offset, record.packed, true));
        records.push_back(record);
    }
};

std::size_t collection(ByteView data, Directory& dir, std::uint32_t selected) {
    const auto version = u32(data, 4);
    require(version == 0x10000 || version == 0x20000);
    dir.face.count = u32(data, 8);
    require(dir.face.count > 0);
    require(dir.face.count <= maxFaces, Error::limit);
    require(selected < dir.face.count, Error::face);
    const std::size_t offsetsEnd = 12 + 4 * dir.face.count;
    const auto headerEnd = offsetsEnd + (version == 0x20000 ? 12 : 0);
    dir.regions.push_back(range(data, 0, headerEnd, false));
    if (version == 0x20000) {
        const auto signature = u32(data, offsetsEnd);
        const auto length = u32(data, offsetsEnd + 4);
        const auto offset = u32(data, offsetsEnd + 8);
        if (signature == dsigTag && length) dir.regions.push_back(range(data, offset, length, true));
        else require(!signature && !length && !offset);
    }
    for (std::size_t i = 0; i < dir.face.count; ++i) {
        const auto offset = u32(data, 12 + 4 * i);
        const auto count = u16(data, offset + 4);
        static_cast<void>(search(count));
        dir.regions.push_back(range(data, offset, 12 + count * 16u, false));
    }
    return u32(data, 12 + 4 * selected);
}

void rawDirectory(ByteView data, Directory& dir, std::uint32_t selected, bool ttc) {
    require(ttc || selected == 0, Error::face);
    const auto start = ttc ? collection(data, dir, selected) : 0;
    require(data.size() % 4 == 0);
    flavor(dir.face, u32(data, start));
    const auto count = u16(data, start + 4);
    const auto expected = search(count);
    require(u16(data, start + 6) == expected.range && u16(data, start + 8) == expected.selector &&
        u16(data, start + 10) == expected.shift);
    if (!ttc) dir.regions.push_back(range(data, 0, 12 + count * 16u, false));
    for (std::size_t i = 0; i < count; ++i) {
        const auto at = start + 12 + i * 16;
        const auto length = u32(data, at + 12);
        dir.add(data, {u32(data, at), u32(data, at + 4), u32(data, at + 8), length, length});
    }
}

void woffDirectory(ByteView data, Directory& dir, Work& work) {
    require(work.options.face == 0, Error::face);
    flavor(dir.face, u32(data, 4));
    require(u32(data, 8) == data.size() && !u16(data, 14));
    const auto count = u16(data, 12);
    static_cast<void>(search(count));
    const auto headerEnd = 44 + 20u * count;
    dir.regions.push_back(range(data, 0, headerEnd, false));
    std::size_t sfntSize = 12 + 16u * count;
    std::size_t tableEnd = headerEnd;
    for (std::size_t i = 0; i < count; ++i) {
        const auto at = 44 + 20 * i;
        const Record record{u32(data, at), u32(data, at + 16), u32(data, at + 4),
            u32(data, at + 12), u32(data, at + 8)};
        require(record.packed <= record.length && (record.packed || !record.length));
        sfntSize += pad(record.length);
        require(sfntSize <= maxBytes, Error::limit);
        dir.add(data, record);
        tableEnd = (std::max)(tableEnd, dir.regions.back().end);
    }
    require(u32(data, 16) == sfntSize);
    const auto meta = u32(data, 24);
    const auto metaSize = u32(data, 28);
    const auto metaOriginal = u32(data, 32);
    const auto priv = u32(data, 36);
    const auto privSize = u32(data, 40);
    if (meta) {
        require(meta == tableEnd && metaSize && metaOriginal);
        dir.regions.push_back(range(data, meta, metaSize, priv != 0));
        tableEnd = dir.regions.back().end;
    } else require(!metaSize && !metaOriginal);
    if (priv) {
        require(priv == tableEnd && privSize);
        dir.regions.push_back(range(data, priv, privSize, false));
        tableEnd = dir.regions.back().end;
    } else require(!privSize);
    require(tableEnd == data.size());
    if (meta || priv) work.notices.push_back({"notice.fonts.woff_extras"});
}

std::size_t sfntSize(const Face& face) {
    std::size_t size = 12 + face.tables.size() * 16;
    for (const auto& [name, table] : face.tables) size += pad(table.size());
    require(size <= maxBytes, Error::limit);
    return size;
}

}

Face unpack(ByteView data, Work& work) {
    Directory dir;
    const auto signature = u32(data, 0);
    require(signature != tag("wOF2"), Error::woff2);
    const bool web = signature == tag("wOFF");
    const bool ttc = signature == tag("ttcf");
    if (web) woffDirectory(data, dir, work);
    else rawDirectory(data, dir, work.options.face, ttc);
    disjoint(dir.regions);
    if (!web && !ttc) require(checksum(data, false, work) == adjustment, Error::checksum);
    std::size_t i = 0;
    for (const auto& record : dir.records) {
        const auto raw = slice(data, record.offset, record.packed);
        auto table = record.packed == record.length ? Bytes(raw.begin(), raw.end()) :
            take(formats::inflate(raw, {record.length, formats::DeflateFormat::Zlib, work.options.stop}), Error::invalid);
        require(table.size() == record.length);
        require(checksum(table, record.name == headTag, work) == record.sum, Error::checksum);
        dir.face.tables.emplace(record.name, std::move(table));
        work.progress(++i, dir.records.size());
    }
    const auto head = dir.face.table("head");
    require(head.size() >= 54 && u32(head, 0) == 0x10000 && u32(head, 12) == 0x5f0f3cf5);
    const auto maxp = dir.face.table("maxp");
    require(maxp.size() >= 6 && u16(maxp, 4) != 0);
    if (dir.face.format() == Format::ttf) {
        require(dir.face.tables.contains(tag("glyf")) && dir.face.tables.contains(tag("loca")));
    } else require(dir.face.tables.contains(tag("CFF ")) || dir.face.tables.contains(tag("CFF2")));
    return std::move(dir.face);
}

Bytes sfnt(Face& face, Work& work) {
    const auto count = static_cast<std::uint16_t>(face.tables.size());
    const auto fields = search(count);
    Bytes result(12 + count * 16u);
    result.reserve(sfntSize(face));
    put32(result, 0, face.flavor);
    put16(result, 4, count);
    put16(result, 6, fields.range);
    put16(result, 8, fields.selector);
    put16(result, 10, fields.shift);
    put16(result, 12, 0);
    std::size_t at = 12;
    std::size_t head = 0;
    for (auto& [name, table] : face.tables) {
        if (name == headTag) {
            head = result.size();
            put32(table, 8, 0);
        }
        put32(result, at, name);
        put32(result, at + 4, checksum(table, false, work));
        put32(result, at + 8, static_cast<std::uint32_t>(result.size()));
        put32(result, at + 12, static_cast<std::uint32_t>(table.size()));
        result.insert(result.end(), table.begin(), table.end());
        result.resize(pad(result.size()));
        at += 16;
        work.progress((at - 12) / 16, count);
    }
    const auto value = adjustment - checksum(result, false, work);
    put32(result, head + 8, value);
    put32(face.tables.at(headTag), 8, value);
    return result;
}

Bytes woff(Face& face, Work& work) {
    const auto count = static_cast<std::uint16_t>(face.tables.size());
    Bytes result(44 + 20u * count);
    const auto size = sfntSize(face);
    put32(result, 0, tag("wOFF"));
    put32(result, 4, face.flavor);
    put16(result, 12, count);
    put32(result, 16, static_cast<std::uint32_t>(size));
    put32(result, 20, u32(face.table("head"), 4));
    std::size_t at = 44;
    std::uint32_t total = 0;
    std::size_t offset = 12 + count * 16u;
    Bytes header(offset);
    put32(header, 0, face.flavor);
    put16(header, 4, count);
    const auto fields = search(count);
    put16(header, 6, fields.range);
    put16(header, 8, fields.selector);
    put16(header, 10, fields.shift);
    for (const auto& [name, table] : face.tables) {
        const auto sum = checksum(table, name == headTag, work);
        const auto dir = 12 + (at - 44) / 20 * 16;
        put32(header, dir, name);
        put32(header, dir + 4, sum);
        put32(header, dir + 8, static_cast<std::uint32_t>(offset));
        put32(header, dir + 12, static_cast<std::uint32_t>(table.size()));
        total += sum;
        offset += pad(table.size());
        at += 20;
    }
    put32(face.tables.at(headTag), 8, adjustment - total - checksum(header, false, work));
    at = 44;
    for (const auto& [name, table] : face.tables) {
        auto compressed = take(formats::deflate(table, {formats::DeflateFormat::Zlib,
            formats::DeflateLevel::Good, {}, work.options.stop}));
        const ByteView packed = compressed.size() < table.size() ? ByteView(compressed) : ByteView(table);
        put32(result, at, name);
        put32(result, at + 4, static_cast<std::uint32_t>(result.size()));
        put32(result, at + 8, static_cast<std::uint32_t>(packed.size()));
        put32(result, at + 12, static_cast<std::uint32_t>(table.size()));
        put32(result, at + 16, u32(header, 12 + (at - 44) / 20 * 16 + 4));
        require(pad(packed.size()) <= maxBytes - result.size(), Error::limit);
        result.insert(result.end(), packed.begin(), packed.end());
        result.resize(pad(result.size()));
        at += 20;
        work.progress((at - 44) / 20, count);
    }
    put32(result, 8, static_cast<std::uint32_t>(result.size()));
    return result;
}

}
