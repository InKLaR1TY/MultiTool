#include "deflate.h"

#include <algorithm>
#include <array>
#include <cstring>

namespace mt::formats {

namespace {

constexpr auto crcTables = [] {
    std::array<std::array<std::uint32_t, 256>, 16> tables{};
    for (std::uint32_t index = 0; index < 256; ++index) {
        std::uint32_t value = index;
        for (int bit = 0; bit < 8; ++bit) value = value & 1 ? value >> 1 ^ 0xEDB88320u : value >> 1;
        tables[0][index] = value;
    }
    for (std::size_t table = 1; table < tables.size(); ++table) {
        for (std::size_t index = 0; index < 256; ++index) {
            const std::uint32_t previous = tables[table - 1][index];
            tables[table][index] = previous >> 8 ^ tables[0][previous & 0xFF];
        }
    }
    return tables;
}();

}

void Crc32::update(ByteView bytes) {
    std::uint32_t crc = state_;
    const std::uint8_t* data = bytes.data();
    std::size_t left = bytes.size();
    const auto& tables = crcTables;
    while (left >= 16) {
        std::uint32_t words[4];
        std::memcpy(words, data, 16);
        words[0] ^= crc;
        crc = 0;
        for (std::size_t word = 0; word < 4; ++word) {
            const std::uint32_t value = words[word];
            const std::size_t table = 12 - 4 * word;
            crc ^= tables[table + 3][value & 0xFF] ^ tables[table + 2][value >> 8 & 0xFF]
                ^ tables[table + 1][value >> 16 & 0xFF] ^ tables[table][value >> 24];
        }
        data += 16;
        left -= 16;
    }
    while (left--) crc = crc >> 8 ^ tables[0][(crc ^ *data++) & 0xFF];
    state_ = crc;
}

void Adler32::update(ByteView bytes) {
    constexpr std::uint32_t modulus = 65521;
    const std::uint8_t* data = bytes.data();
    std::size_t left = bytes.size();
    std::uint32_t low = low_;
    std::uint32_t high = high_;
    while (left) {
        std::size_t count = std::min<std::size_t>(left, 5552);
        left -= count;
        for (; count >= 8; count -= 8, data += 8) {
            low += data[0]; high += low;
            low += data[1]; high += low;
            low += data[2]; high += low;
            low += data[3]; high += low;
            low += data[4]; high += low;
            low += data[5]; high += low;
            low += data[6]; high += low;
            low += data[7]; high += low;
        }
        while (count--) {
            low += *data++;
            high += low;
        }
        low %= modulus;
        high %= modulus;
    }
    low_ = low;
    high_ = high;
}

std::uint32_t crc32(ByteView bytes) {
    Crc32 crc;
    crc.update(bytes);
    return crc.value();
}

std::uint32_t adler32(ByteView bytes) {
    Adler32 adler;
    adler.update(bytes);
    return adler.value();
}

}
