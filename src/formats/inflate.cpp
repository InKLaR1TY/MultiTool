#include "deflate.h"

#include "deflate_tables.h"
#include "detail.h"

#include <algorithm>
#include <array>
#include <cstring>

namespace mt::formats {

namespace {

constexpr std::uint32_t literalFlag = 1u << 15;
constexpr std::uint32_t specialFlag = 1u << 14;
constexpr std::uint32_t endFlag = 1u << 13;
constexpr std::uint32_t subtableFlag = 1u << 12;

constexpr std::uint32_t makeEntry(std::uint32_t value, unsigned bits, unsigned extra = 0, std::uint32_t flags = 0) {
    return value << 16 | flags | extra << 6 | bits;
}

constexpr unsigned bitsOf(std::uint32_t entry) {
    return entry & 0x3F;
}

constexpr unsigned extraOf(std::uint32_t entry) {
    return entry >> 6 & 0x3F;
}

unsigned reverseBits(unsigned code, unsigned length) {
    unsigned result = 0;
    while (length--) {
        result = result << 1 | (code & 1);
        code >>= 1;
    }
    return result;
}

[[noreturn]] void corrupt(const char* detail) {
    detail::fail("deflate.corrupt", detail);
}

template<std::size_t Size, unsigned Root>
struct Table {
    static constexpr unsigned root = Root;
    std::array<std::uint32_t, Size> entries;

    template<class MakeSymbol>
    void build(std::span<const std::uint8_t> lengths, MakeSymbol makeSymbol) {
        std::array<unsigned, 16> counts{};
        for (const std::uint8_t length : lengths) ++counts[length];
        counts[0] = 0;
        unsigned longest = 15;
        while (longest && !counts[longest]) --longest;
        entries.fill(makeEntry(0, 0, 0, specialFlag));
        if (!longest) return;
        int left = 1;
        for (unsigned length = 1; length <= 15; ++length) {
            left = left * 2 - static_cast<int>(counts[length]);
            if (left < 0) corrupt("over-subscribed code");
        }
        if (left > 0 && (longest != 1 || counts[1] != 1)) corrupt("incomplete code");

        std::array<unsigned, 17> offsets{};
        for (unsigned length = 1; length <= 15; ++length) offsets[length + 1] = offsets[length] + counts[length];
        std::array<std::uint16_t, 320> sorted{};
        for (std::size_t symbol = 0; symbol < lengths.size(); ++symbol) {
            if (lengths[symbol]) sorted[offsets[lengths[symbol]]++] = static_cast<std::uint16_t>(symbol);
        }

        unsigned code = 0;
        std::size_t position = 0;
        std::size_t next = std::size_t{1} << Root;
        std::size_t subtable = 0;
        unsigned subtableBits = 0;
        unsigned prefix = ~0u;
        for (unsigned length = 1; length <= longest; ++length, code <<= 1) {
            for (unsigned index = 0; index < counts[length]; ++index, ++code) {
                const unsigned symbol = sorted[position++];
                const unsigned reversed = reverseBits(code, length);
                if (length <= Root) {
                    const std::uint32_t entry = makeSymbol(symbol, length);
                    for (std::size_t slot = reversed; slot < std::size_t{1} << Root; slot += std::size_t{1} << length) {
                        entries[slot] = entry;
                    }
                    continue;
                }
                const unsigned low = reversed & ((1u << Root) - 1);
                if (low != prefix) {
                    prefix = low;
                    subtableBits = length - Root;
                    int room = 1 << subtableBits;
                    unsigned remaining = counts[length] - index;
                    while (subtableBits + Root < longest) {
                        room -= static_cast<int>(remaining);
                        if (room <= 0) break;
                        ++subtableBits;
                        room <<= 1;
                        remaining = counts[subtableBits + Root];
                    }
                    subtable = next;
                    next += std::size_t{1} << subtableBits;
                    if (next > Size) corrupt("code table");
                    entries[low] = makeEntry(static_cast<std::uint32_t>(subtable), Root, subtableBits, specialFlag | subtableFlag);
                }
                const std::uint32_t entry = makeSymbol(symbol, length - Root);
                for (std::size_t slot = reversed >> Root; slot < std::size_t{1} << subtableBits;
                    slot += std::size_t{1} << (length - Root)) {
                    entries[subtable + slot] = entry;
                }
            }
        }
    }
};

struct Codes {
    Table<4096, 11> literals;
    Table<1024, 8> distances;

    void build(std::span<const std::uint8_t> literalLengths, std::span<const std::uint8_t> distanceLengths) {
        literals.build(literalLengths, [](unsigned symbol, unsigned bits) {
            if (symbol < 256) return makeEntry(symbol, bits, 0, literalFlag);
            if (symbol == 256) return makeEntry(0, bits, 0, specialFlag | endFlag);
            if (symbol > 285) return makeEntry(0, bits, 0, specialFlag);
            return makeEntry(detail::lengthBase[symbol - 257], bits, detail::lengthExtra[symbol - 257]);
        });
        distances.build(distanceLengths, [](unsigned symbol, unsigned bits) {
            if (symbol > 29) return makeEntry(0, bits, 0, specialFlag);
            return makeEntry(detail::distanceBase[symbol], bits, detail::distanceExtra[symbol]);
        });
    }
};

const Codes& fixedCodes() {
    static const auto codes = [] {
        auto result = std::make_unique<Codes>();
        const auto literals = detail::fixedLiteralLengths();
        std::array<std::uint8_t, 32> distances{};
        distances.fill(5);
        result->build(literals, distances);
        return result;
    }();
    return *codes;
}

constexpr std::size_t inputSize = 1u << 16;
constexpr std::size_t historySize = 1u << 15;
constexpr std::size_t outputSize = historySize + (1u << 17);
constexpr std::size_t outputSlack = 258 + 32;
constexpr std::size_t keptInput = 16;

}

struct InflateSource::State {
    enum class Phase { Header, Block, Stored, Symbols, Trailer, Done };

    State(ByteSource& source, InflateOptions settings) : input(source), options(std::move(settings)) {}

    ByteSource& input;
    InflateOptions options;
    GzipHeader header;
    Bytes in = Bytes(keptInput + inputSize);
    std::size_t inPosition = 0;
    std::size_t inEnd = 0;
    std::uint64_t loaded = 0;
    bool inputEnded = false;
    std::uint64_t bits = 0;
    unsigned bitCount = 0;
    unsigned missing = 0;

    Bytes out = Bytes(outputSize + outputSlack);
    std::size_t outPosition = 0;
    std::size_t delivered = 0;
    std::uint64_t total = 0;
    std::uint64_t memberTotal = 0;

    Phase phase = Phase::Header;
    bool lastBlock = false;
    bool firstMember = true;
    std::size_t storedLeft = 0;
    Codes dynamic;
    const Codes* codes = nullptr;
    Crc32 crc;
    Adler32 adler;
    std::optional<Error> failure;

    bool loadInput() {
        if (inputEnded) return false;
        const std::size_t kept = std::min(inPosition, keptInput);
        if (kept) std::memmove(in.data(), in.data() + inPosition - kept, kept);
        inPosition = kept;
        inEnd = kept;
        const std::size_t count = detail::need(input.read(std::span(in).subspan(kept, inputSize)));
        if (!count) {
            inputEnded = true;
            return false;
        }
        inEnd += count;
        loaded += count;
        return true;
    }

    void refill() {
        if (inEnd - inPosition >= 8) {
            std::uint64_t word;
            std::memcpy(&word, in.data() + inPosition, 8);
            bits |= word << bitCount;
            inPosition += (63 - bitCount) >> 3;
            bitCount |= 56;
            return;
        }
        while (bitCount <= 56) {
            if (inPosition == inEnd && !loadInput()) {
                ++missing;
            } else {
                bits |= static_cast<std::uint64_t>(in[inPosition++]) << bitCount;
            }
            bitCount += 8;
        }
        if (missing * 8 > bitCount) detail::fail("truncated");
    }

    void drop(unsigned count) {
        bits >>= count;
        bitCount -= count;
    }

    unsigned take(unsigned count) {
        if (bitCount < count) refill();
        const auto value = static_cast<unsigned>(bits & ((std::uint64_t{1} << count) - 1));
        drop(count);
        if (missing * 8 > bitCount) detail::fail("truncated");
        return value;
    }

    void alignToByte() {
        drop(bitCount & 7);
        inPosition -= bitCount / 8 - missing;
        bits = 0;
        bitCount = 0;
        missing = 0;
    }

    unsigned byte() {
        return take(8);
    }

    std::uint32_t word32() {
        const std::uint32_t low = take(16);
        return low | static_cast<std::uint32_t>(take(16)) << 16;
    }

    std::uint64_t used() const {
        return loaded - (inEnd - inPosition) - (bitCount / 8 - missing);
    }

    std::string zeroTerminated() {
        std::string text;
        while (const unsigned value = byte()) {
            if (text.size() >= 65536) corrupt("gzip header");
            text += static_cast<char>(value);
        }
        return text;
    }

    void readHeader() {
        memberTotal = 0;
        crc = {};
        adler = {};
        if (options.format == DeflateFormat::Zlib) {
            const unsigned method = byte();
            const unsigned flags = byte();
            if ((method << 8 | flags) % 31 || (method & 15) != 8 || method >> 4 > 7) corrupt("zlib header");
            if (flags & 0x20) detail::fail("deflate.unsupported", "preset dictionary");
        } else if (options.format == DeflateFormat::Gzip) {
            if (byte() != 0x1F || byte() != 0x8B) corrupt("gzip signature");
            if (byte() != 8) detail::fail("deflate.unsupported", "gzip method");
            const unsigned flags = byte();
            if (flags & 0xE0) detail::fail("deflate.unsupported", "gzip flags");
            const std::uint32_t modified = word32();
            take(16);
            if (flags & 4) {
                for (unsigned left = take(16); left; --left) byte();
            }
            std::string name;
            if (flags & 8) name = zeroTerminated();
            if (flags & 16) zeroTerminated();
            if (flags & 2) take(16);
            if (firstMember) header = {std::move(name), modified};
        }
        phase = Phase::Block;
    }

    void readTrailer() {
        alignToByte();
        if (options.format == DeflateFormat::Zlib) {
            std::uint32_t expected = 0;
            for (int index = 0; index < 4; ++index) expected = expected << 8 | byte();
            if (expected != adler.value()) detail::fail("checksum", "adler32");
        } else if (options.format == DeflateFormat::Gzip) {
            if (word32() != crc.value()) detail::fail("checksum", "crc32");
            if (word32() != static_cast<std::uint32_t>(memberTotal)) corrupt("gzip length");
        }
        alignToByte();
        phase = Phase::Done;
        if (options.format != DeflateFormat::Gzip) return;
        while (inEnd - inPosition < 2) {
            const std::size_t position = inPosition;
            const std::size_t end = inEnd;
            if (end - position == 1) {
                const std::uint8_t kept = in[position];
                if (kept != 0x1F || !loadAfterByte(kept)) return;
            } else if (!loadInput()) {
                return;
            }
        }
        if (in[inPosition] == 0x1F && in[inPosition + 1] == 0x8B) {
            firstMember = false;
            lastBlock = false;
            phase = Phase::Header;
        }
    }

    bool loadAfterByte(std::uint8_t kept) {
        ++inPosition;
        if (!loadInput()) {
            --inPosition;
            in[inPosition] = kept;
            return false;
        }
        --inPosition;
        return true;
    }

    void readBlockHeader() {
        if (lastBlock) {
            phase = Phase::Trailer;
            return;
        }
        lastBlock = take(1) != 0;
        const unsigned type = take(2);
        if (type == 0) {
            alignToByte();
            const unsigned length = take(16);
            const unsigned inverse = take(16);
            if ((length ^ inverse) != 0xFFFF) corrupt("stored length");
            alignToByte();
            storedLeft = length;
            phase = Phase::Stored;
        } else if (type == 1) {
            codes = &fixedCodes();
            phase = Phase::Symbols;
        } else if (type == 2) {
            readDynamicCodes();
            phase = Phase::Symbols;
        } else {
            corrupt("block type");
        }
    }

    void readDynamicCodes() {
        const unsigned literalCount = take(5) + 257;
        const unsigned distanceCount = take(5) + 1;
        const unsigned lengthCount = take(4) + 4;
        if (literalCount > 286 || distanceCount > 30) corrupt("code counts");
        std::array<std::uint8_t, 19> order{};
        for (unsigned index = 0; index < lengthCount; ++index) {
            order[detail::codeLengthOrder[index]] = static_cast<std::uint8_t>(take(3));
        }
        Table<128, 7> lengthCodes;
        lengthCodes.build(order, [](unsigned symbol, unsigned length) { return makeEntry(symbol, length, 0, literalFlag); });
        std::array<std::uint8_t, 320> lengths{};
        unsigned position = 0;
        while (position < literalCount + distanceCount) {
            if (bitCount < 14) refill();
            const std::uint32_t entry = lengthCodes.entries[bits & 127];
            if (!(entry & literalFlag)) corrupt("length code");
            drop(bitsOf(entry));
            const unsigned symbol = entry >> 16;
            if (symbol < 16) {
                lengths[position++] = static_cast<std::uint8_t>(symbol);
                continue;
            }
            if (symbol == 16 && !position) corrupt("length repeat");
            const std::uint8_t value = symbol == 16 ? lengths[position - 1] : std::uint8_t{0};
            unsigned repeat = symbol == 16 ? 3 + take(2) : symbol == 17 ? 3 + take(3) : 11 + take(7);
            if (position + repeat > literalCount + distanceCount) corrupt("length repeat");
            while (repeat--) lengths[position++] = value;
        }
        if (!lengths[256]) corrupt("no end code");
        dynamic.build(std::span(lengths).first(literalCount), std::span(lengths).subspan(literalCount, distanceCount));
        codes = &dynamic;
    }

    void copyStored() {
        while (storedLeft && outPosition < outputSize) {
            if (inPosition == inEnd && !loadInput()) detail::fail("truncated");
            const std::size_t count = std::min({storedLeft, inEnd - inPosition, outputSize - outPosition});
            std::memcpy(out.data() + outPosition, in.data() + inPosition, count);
            inPosition += count;
            outPosition += count;
            storedLeft -= count;
        }
        if (!storedLeft) phase = Phase::Block;
    }

    static void copyMatch(std::uint8_t* target, std::size_t distance, std::size_t length) {
        const std::uint8_t* source = target - distance;
        std::uint8_t* const end = target + length;
        if (distance >= 16) {
            do {
                std::memcpy(target, source, 16);
                target += 16;
                source += 16;
            } while (target < end);
        } else if (distance >= 8) {
            do {
                std::memcpy(target, source, 8);
                target += 8;
                source += 8;
            } while (target < end);
        } else if (distance == 1) {
            std::memset(target, *source, length);
        } else {
            do *target++ = *source++; while (target < end);
        }
    }

    void decodeSymbols() {
        constexpr std::uint64_t literalMask = (1u << decltype(Codes::literals)::root) - 1;
        constexpr std::uint64_t distanceMask = (1u << decltype(Codes::distances)::root) - 1;
        const std::uint32_t* const literals = codes->literals.entries.data();
        const std::uint32_t* const distances = codes->distances.entries.data();
        std::uint8_t* const base = out.data();
        std::uint8_t* target = base + outPosition;
        std::uint8_t* const targetEnd = base + outputSize;
        std::uint64_t window = bits;
        unsigned count = bitCount;
        const std::uint8_t* source = in.data() + inPosition;
        const std::uint8_t* sourceEnd = in.data() + inEnd;

        const auto store = [&] {
            bits = window;
            bitCount = count;
            inPosition = static_cast<std::size_t>(source - in.data());
            outPosition = static_cast<std::size_t>(target - base);
        };
        const auto refillWindow = [&] {
            if (sourceEnd - source >= 8) {
                std::uint64_t word;
                std::memcpy(&word, source, 8);
                window |= word << count;
                source += (63 - count) >> 3;
                count |= 56;
                return;
            }
            store();
            refill();
            window = bits;
            count = bitCount;
            source = in.data() + inPosition;
            sourceEnd = in.data() + inEnd;
        };
        const auto consume = [&](unsigned amount) {
            window >>= amount;
            count -= amount;
        };
        const auto extraBits = [&](std::uint32_t entry) {
            return static_cast<std::uint32_t>(window & ((1u << extraOf(entry)) - 1));
        };

        while (target < targetEnd) {
            refillWindow();
            std::uint32_t entry = literals[window & literalMask];
            if (entry & literalFlag) {
                consume(bitsOf(entry));
                *target++ = static_cast<std::uint8_t>(entry >> 16);
                entry = literals[window & literalMask];
                if (entry & literalFlag) {
                    consume(bitsOf(entry));
                    *target++ = static_cast<std::uint8_t>(entry >> 16);
                    entry = literals[window & literalMask];
                    if (entry & literalFlag) {
                        consume(bitsOf(entry));
                        *target++ = static_cast<std::uint8_t>(entry >> 16);
                        continue;
                    }
                }
                refillWindow();
            }
            if (entry & specialFlag) {
                if (entry & subtableFlag) {
                    consume(bitsOf(entry));
                    entry = literals[(entry >> 16) + extraBits(entry)];
                    if (entry & literalFlag) {
                        consume(bitsOf(entry));
                        *target++ = static_cast<std::uint8_t>(entry >> 16);
                        continue;
                    }
                }
                if (entry & endFlag) {
                    consume(bitsOf(entry));
                    store();
                    if (missing * 8 > bitCount) detail::fail("truncated");
                    phase = Phase::Block;
                    return;
                }
                if (entry & specialFlag) {
                    store();
                    corrupt("literal code");
                }
            }
            consume(bitsOf(entry));
            const std::size_t length = (entry >> 16) + extraBits(entry);
            consume(extraOf(entry));
            entry = distances[window & distanceMask];
            if (entry & subtableFlag) {
                consume(bitsOf(entry));
                entry = distances[(entry >> 16) + extraBits(entry)];
            }
            if (entry & specialFlag) {
                store();
                corrupt("distance code");
            }
            consume(bitsOf(entry));
            const std::size_t distance = (entry >> 16) + extraBits(entry);
            consume(extraOf(entry));
            if (distance > static_cast<std::size_t>(target - base)) {
                store();
                corrupt("distance too far");
            }
            copyMatch(target, distance, length);
            target += length;
        }
        store();
    }

    void fill() {
        detail::checkStop(options.stop);
        if (outPosition > historySize) {
            std::memmove(out.data(), out.data() + outPosition - historySize, historySize);
            outPosition = historySize;
        }
        delivered = outPosition;
        while (outPosition < outputSize && phase != Phase::Done) {
            if (phase == Phase::Block) detail::checkStop(options.stop);
            switch (phase) {
            case Phase::Header: readHeader(); break;
            case Phase::Block: readBlockHeader(); break;
            case Phase::Stored: copyStored(); break;
            case Phase::Symbols: decodeSymbols(); break;
            case Phase::Trailer:
                account();
                readTrailer();
                break;
            case Phase::Done: break;
            }
        }
        account();
    }

    std::size_t accounted = 0;

    void account() {
        const std::size_t start = std::max(accounted, delivered);
        const ByteView fresh = ByteView(out).subspan(start, outPosition - start);
        accounted = outPosition;
        total += fresh.size();
        memberTotal += fresh.size();
        if (options.format == DeflateFormat::Zlib) adler.update(fresh);
        if (options.format == DeflateFormat::Gzip) crc.update(fresh);
        if (total > options.maxOutput) detail::fail("too_large", std::to_string(options.maxOutput));
    }

    std::size_t read(std::span<std::uint8_t> buffer) {
        if (buffer.empty()) return 0;
        while (delivered == outPosition) {
            if (phase == Phase::Done) return 0;
            accounted = 0;
            fill();
        }
        const std::size_t count = std::min(buffer.size(), outPosition - delivered);
        std::memcpy(buffer.data(), out.data() + delivered, count);
        delivered += count;
        return count;
    }
};

InflateSource::InflateSource(ByteSource& input, InflateOptions options)
    : state_(std::make_unique<State>(input, std::move(options))) {}

InflateSource::~InflateSource() = default;

Result<std::size_t> InflateSource::read(std::span<std::uint8_t> buffer) {
    if (state_->failure) return *state_->failure;
    auto result = detail::guarded([&] { return state_->read(buffer); });
    if (!result) {
        const bool pastEnd = state_->missing * 8 > state_->bitCount;
        state_->failure = pastEnd && !result.cancelled() ? Error{"error.formats.truncated", {}} : result.error();
        return *state_->failure;
    }
    return result;
}

std::uint64_t InflateSource::consumed() const {
    return state_->used();
}

std::uint64_t InflateSource::produced() const {
    return state_->total;
}

const GzipHeader& InflateSource::gzipHeader() const {
    return state_->header;
}

Result<Bytes> inflate(ByteView input, const InflateOptions& options) {
    return detail::guarded([&] {
        MemorySource source(input);
        InflateSource inflater(source, options);
        return detail::need(readAll(inflater, options.maxOutput));
    });
}

}
