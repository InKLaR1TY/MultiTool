#pragma once

#include "support.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <fstream>

namespace documents_test::legacy {

using mt::formats::Bytes;

constexpr std::uint32_t freeSector = 0xFFFFFFFF, endSector = 0xFFFFFFFE, fatSector = 0xFFFFFFFD, difatSector = 0xFFFFFFFC;

inline void put(Bytes& bytes, std::size_t at, std::uint64_t value, unsigned width) {
    for (unsigned i = 0; i < width; ++i) bytes[at + i] = static_cast<std::uint8_t>(value >> (8u * i));
}

inline void append(Bytes& bytes, std::uint64_t value, unsigned width) {
    const auto at = bytes.size();
    bytes.resize(at + width);
    put(bytes, at, value, width);
}

inline void append(Bytes& bytes, const Bytes& value) {
    bytes.insert(bytes.end(), value.begin(), value.end());
}

inline std::uint32_t word32(const Bytes& bytes, std::size_t at) {
    std::uint32_t value = 0;
    for (unsigned i = 0; i < 4; ++i) value |= std::uint32_t{bytes.at(at + i)} << (8u * i);
    return value;
}

template<class Value>
void hasError(const mt::formats::Result<Value>& result, std::string_view key) {
    MT_CHECK(!result);
    MT_EQ(result.error().key, key);
}

inline Bytes narrow(std::string_view text) { return Bytes(text.begin(), text.end()); }

inline Bytes wide(std::u16string_view text) {
    Bytes bytes;
    for (const auto letter : text) append(bytes, letter, 2);
    return bytes;
}

inline void write(const std::filesystem::path& path, const Bytes& bytes) {
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    MT_CHECK(file);
    file.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    file.close();
    MT_CHECK(file);
}

inline Bytes record(std::uint16_t type, const Bytes& body = {}, std::uint16_t flags = 0) {
    Bytes bytes;
    append(bytes, flags, 2);
    append(bytes, type, 2);
    append(bytes, body.size(), 4);
    append(bytes, body);
    return bytes;
}

using Stream = std::pair<std::u16string, Bytes>;

class Compound {
public:
    explicit Compound(std::size_t sectorSize) : size_(sectorSize) {}

    Bytes make(const std::vector<Stream>& files) {
        const auto dirSize = ((files.size() + 1) * 128 + size_ - 1) / size_ * size_;
        Bytes directory(dirSize);
        const auto dir = add(directory);
        Bytes contents;
        std::vector<std::uint32_t> mini;
        for (std::size_t i = 0; i < files.size(); ++i) {
            const auto& [name, data] = files[i];
            auto start = endSector;
            if (data.size() >= 4096) start = add(data);
            else if (!data.empty()) {
                start = static_cast<std::uint32_t>(mini.size());
                append(contents, data);
                contents.resize((contents.size() + 63) / 64 * 64);
                while (mini.size() < contents.size() / 64) mini.push_back(static_cast<std::uint32_t>(mini.size() + 1));
                mini.back() = endSector;
            }
            addEntry(directory, i + 1, name, 2, start, data.size());
        }
        const auto root = add(contents);
        addEntry(directory, 0, u"Root Entry", 5, root, contents.size());
        if (!files.empty()) {
            std::vector<std::size_t> order;
            for (std::size_t i = 0; i < files.size(); ++i) order.push_back(i);
            std::ranges::sort(order, [&](std::size_t left, std::size_t right) {
                const auto& a = files[left].first;
                const auto& b = files[right].first;
                if (a.size() != b.size()) return a.size() < b.size();
                return folded(a) < folded(b);
            });
            put(directory, 76, tree(directory, order, 0, order.size(), 0, deepest(order.size())), 4);
        }
        for (std::size_t i = 0; i < dirSize; i += size_) {
            std::copy_n(directory.data() + i, size_, sectors_[dir + i / size_].data());
        }
        Bytes miniTable;
        for (const auto link : mini) append(miniTable, link, 4);
        miniTable.resize((miniTable.size() + size_ - 1) / size_ * size_, 255);
        const auto miniStart = add(miniTable);
        return finish(static_cast<std::uint32_t>(dirSize / size_), miniStart, static_cast<std::uint32_t>(miniTable.size() / size_));
    }

private:
    std::size_t size_;
    std::vector<Bytes> sectors_;
    std::vector<std::uint32_t> fat_;

    static std::u16string folded(std::u16string name) {
        for (auto& c : name) if (c >= u'a' && c <= u'z') c = static_cast<char16_t>(c - u'a' + u'A');
        return name;
    }

    static std::size_t deepest(std::size_t count) {
        std::size_t level = 0;
        while (count >>= 1) ++level;
        return level;
    }

    static std::uint32_t tree(Bytes& directory, const std::vector<std::size_t>& order, std::size_t begin,
        std::size_t end, std::size_t level, std::size_t last) {
        if (begin == end) return freeSector;
        const auto middle = begin + (end - begin) / 2;
        const auto id = order[middle] + 1;
        const auto entry = id * 128;
        directory[entry + 67] = static_cast<std::uint8_t>(level && level == last ? 0 : 1);
        put(directory, entry + 68, tree(directory, order, begin, middle, level + 1, last), 4);
        put(directory, entry + 72, tree(directory, order, middle + 1, end, level + 1, last), 4);
        return static_cast<std::uint32_t>(id);
    }

    std::uint32_t add(const Bytes& bytes) {
        if (bytes.empty()) return endSector;
        const auto first = static_cast<std::uint32_t>(sectors_.size());
        for (std::size_t i = 0; i < bytes.size(); i += size_) {
            Bytes sector(size_);
            std::copy_n(bytes.data() + i, std::min(size_, bytes.size() - i), sector.data());
            sectors_.push_back(std::move(sector));
            fat_.push_back(static_cast<std::uint32_t>(sectors_.size()));
        }
        fat_.back() = endSector;
        return first;
    }

    static void addEntry(Bytes& dir, std::size_t index, std::u16string_view name, std::uint8_t type, std::uint32_t first, std::size_t length) {
        const auto at = index * 128;
        const auto encoded = wide(name);
        std::ranges::copy(encoded, dir.data() + at);
        put(dir, at + 64, encoded.size() + 2, 2);
        dir[at + 66] = type;
        dir[at + 67] = 1;
        for (const auto offset : {68u, 72u, 76u}) put(dir, at + offset, freeSector, 4);
        put(dir, at + 116, first, 4);
        put(dir, at + 120, length, 8);
    }

    Bytes finish(std::uint32_t dirCount, std::uint32_t miniStart, std::uint32_t miniCount) {
        const auto firstFat = sectors_.size();
        const auto per = size_ / 4;
        std::size_t fatCount = 0, difatCount = 0;
        while ((firstFat + fatCount + difatCount + per - 1) / per > fatCount) {
            ++fatCount;
            if (fatCount > 109) difatCount = (fatCount - 109 + per - 2) / (per - 1);
        }
        const auto firstDifat = firstFat + fatCount;
        fat_.resize(firstDifat, fatSector);
        fat_.resize(firstDifat + difatCount, difatSector);
        fat_.resize(fatCount * per, freeSector);
        for (std::size_t i = 0; i < fatCount; ++i) {
            Bytes sector(size_);
            for (std::size_t j = 0; j < per; ++j) put(sector, j * 4, fat_[i * per + j], 4);
            sectors_.push_back(std::move(sector));
        }
        for (std::size_t i = 0; i < difatCount; ++i) {
            Bytes sector(size_, 255);
            for (std::size_t j = 0; j < per - 1; ++j) {
                const auto id = 109 + i * (per - 1) + j;
                if (id < fatCount) put(sector, j * 4, firstFat + id, 4);
            }
            put(sector, size_ - 4, i + 1 < difatCount ? firstDifat + i + 1 : endSector, 4);
            sectors_.push_back(std::move(sector));
        }

        Bytes bytes(size_);
        constexpr std::array<std::uint8_t, 8> signature{0xD0, 0xCF, 0x11, 0xE0, 0xA1, 0xB1, 0x1A, 0xE1};
        std::ranges::copy(signature, bytes.begin());
        put(bytes, 24, 0x003E, 2);
        put(bytes, 26, size_ == 512 ? 3u : 4u, 2);
        put(bytes, 28, 0xFFFE, 2);
        put(bytes, 30, size_ == 512 ? 9u : 12u, 2);
        put(bytes, 32, 6, 2);
        put(bytes, 40, size_ == 512 ? 0u : dirCount, 4);
        put(bytes, 44, fatCount, 4);
        put(bytes, 56, 4096, 4);
        put(bytes, 60, miniStart, 4);
        put(bytes, 64, miniCount, 4);
        put(bytes, 68, difatCount ? firstDifat : endSector, 4);
        put(bytes, 72, difatCount, 4);
        for (std::size_t i = 0; i < 109; ++i) put(bytes, 76 + i * 4, i < fatCount ? firstFat + i : freeSector, 4);
        bytes.reserve((sectors_.size() + 1) * size_);
        for (const auto& sector : sectors_) append(bytes, sector);
        return bytes;
    }
};

}
