#include "deflate.h"

#include "deflate_tables.h"
#include "detail.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cstring>

namespace mt::formats {

namespace {

constexpr std::size_t historySize = 1u << 15;
constexpr std::size_t segmentSize = 1u << 18;
constexpr std::size_t minMatch = 3;
constexpr std::size_t maxMatch = 258;
constexpr std::size_t niceMatch = 130;
constexpr std::size_t lazyLimit = 32;
constexpr std::size_t maxTokens = 1u << 15;
constexpr std::size_t flushSize = 1u << 16;
constexpr std::size_t pendingSize = flushSize + maxTokens * 6 + 8192;
constexpr unsigned hashBits = 15;
constexpr std::uint32_t noPosition = 0xFFFFFFFF;

constexpr auto lengthSymbols = [] {
    std::array<std::uint8_t, maxMatch + 1> symbols{};
    for (std::size_t length = minMatch; length <= maxMatch; ++length) {
        std::uint8_t symbol = 28;
        while (detail::lengthBase[symbol] > length) --symbol;
        symbols[length] = symbol;
    }
    return symbols;
}();

unsigned distanceSymbol(unsigned distance) {
    if (distance <= 4) return distance - 1;
    const unsigned value = distance - 1;
    const unsigned top = static_cast<unsigned>(std::bit_width(value)) - 1;
    return top * 2 + (value >> (top - 1) & 1);
}

void buildLengths(std::span<const std::uint32_t> frequencies, std::span<std::uint8_t> lengths, unsigned limit) {
    struct Node {
        std::uint64_t weight;
        std::uint16_t symbol;
    };
    std::array<Node, 288> leaves;
    std::size_t used = 0;
    std::fill(lengths.begin(), lengths.end(), std::uint8_t{0});
    for (std::size_t symbol = 0; symbol < frequencies.size(); ++symbol) {
        if (frequencies[symbol]) leaves[used++] = {frequencies[symbol], static_cast<std::uint16_t>(symbol)};
    }
    for (std::size_t symbol = 0; used < 2; ++symbol) {
        if (!frequencies[symbol]) leaves[used++] = {1, static_cast<std::uint16_t>(symbol)};
    }
    std::sort(leaves.begin(), leaves.begin() + static_cast<std::ptrdiff_t>(used), [](const Node& left, const Node& right) {
        return left.weight != right.weight ? left.weight < right.weight : left.symbol < right.symbol;
    });

    std::array<std::uint64_t, 288> weights{};
    std::array<std::uint16_t, 576> parents{};
    std::size_t leaf = 0;
    std::size_t inner = 0;
    std::size_t made = 0;
    const auto smallest = [&]() -> std::size_t {
        if (leaf < used && (inner == made || leaves[leaf].weight <= weights[inner])) return leaf++;
        return used + inner++;
    };
    const auto weightOf = [&](std::size_t node) { return node < used ? leaves[node].weight : weights[node - used]; };
    while (made < used - 1) {
        const std::size_t first = smallest();
        const std::size_t second = smallest();
        weights[made] = weightOf(first) + weightOf(second);
        parents[first] = parents[second] = static_cast<std::uint16_t>(used + made);
        ++made;
    }
    std::array<std::uint16_t, 576> depths{};
    std::array<std::uint32_t, 16> counts{};
    for (std::size_t node = used + made - 1; node-- > 0;) {
        depths[node] = static_cast<std::uint16_t>(depths[parents[node]] + 1);
        if (node < used) ++counts[std::min<unsigned>(depths[node], limit)];
    }
    std::uint32_t total = 0;
    for (unsigned length = 1; length <= limit; ++length) total += counts[length] << (limit - length);
    while (total > 1u << limit) {
        --counts[limit];
        for (unsigned length = limit - 1; length; --length) {
            if (!counts[length]) continue;
            --counts[length];
            counts[length + 1] += 2;
            break;
        }
        --total;
    }
    std::size_t position = 0;
    for (unsigned length = limit; length; --length) {
        for (std::uint32_t index = 0; index < counts[length]; ++index) {
            lengths[leaves[position++].symbol] = static_cast<std::uint8_t>(length);
        }
    }
}

void buildCodes(std::span<const std::uint8_t> lengths, std::span<std::uint16_t> codes) {
    std::array<unsigned, 17> next{};
    for (const std::uint8_t length : lengths) ++next[length + 1u];
    next[1] = 0;
    for (unsigned length = 1, code = 0; length <= 15; ++length) {
        const unsigned count = next[length + 1];
        next[length] = code;
        code = (code + count) << 1;
    }
    for (std::size_t symbol = 0; symbol < lengths.size(); ++symbol) {
        const unsigned length = lengths[symbol];
        if (!length) continue;
        unsigned code = next[length]++;
        unsigned reversed = 0;
        for (unsigned bit = 0; bit < length; ++bit, code >>= 1) reversed = reversed << 1 | (code & 1);
        codes[symbol] = static_cast<std::uint16_t>(reversed);
    }
}

struct CodeSet {
    std::array<std::uint8_t, 288> literalLengths{};
    std::array<std::uint16_t, 288> literalCodes{};
    std::array<std::uint8_t, 30> distanceLengths{};
    std::array<std::uint16_t, 30> distanceCodes{};
};

const CodeSet& fixedSet() {
    static const CodeSet set = [] {
        CodeSet result;
        result.literalLengths = detail::fixedLiteralLengths();
        result.distanceLengths.fill(5);
        buildCodes(result.literalLengths, result.literalCodes);
        buildCodes(result.distanceLengths, result.distanceCodes);
        return result;
    }();
    return set;
}

std::size_t matchLength(const std::uint8_t* left, const std::uint8_t* right, std::size_t limit) {
    std::size_t length = 0;
    while (length + 8 <= limit) {
        std::uint64_t first;
        std::uint64_t second;
        std::memcpy(&first, left + length, 8);
        std::memcpy(&second, right + length, 8);
        if (const std::uint64_t difference = first ^ second) {
            return length + static_cast<std::size_t>(std::countr_zero(difference)) / 8;
        }
        length += 8;
    }
    while (length < limit && left[length] == right[length]) ++length;
    return length;
}

}

struct DeflateSink::State {
    State(ByteSink& sink, DeflateOptions settings) : output(sink), options(std::move(settings)) {
        head.fill(noPosition);
        previous.fill(noPosition);
        tokens.reserve(maxTokens + 1);
    }

    ByteSink& output;
    DeflateOptions options;
    Bytes window = Bytes(historySize + segmentSize + 8);
    std::size_t start = 0;
    std::size_t end = 0;
    std::size_t blockStart = 0;
    std::array<std::uint32_t, 1u << hashBits> head;
    std::array<std::uint32_t, historySize> previous;
    std::vector<std::uint32_t> tokens;
    std::array<std::uint32_t, 288> literalFrequencies{};
    std::array<std::uint32_t, 30> distanceFrequencies{};
    Bytes pending = Bytes(pendingSize);
    std::size_t used = 0;
    std::uint64_t bits = 0;
    unsigned bitCount = 0;
    std::uint64_t written = 0;
    std::uint64_t consumed = 0;
    bool headerDone = false;
    bool finished = false;
    Crc32 crc;
    Adler32 adler;
    std::optional<Error> failure;

    void put(std::uint64_t value, unsigned count) {
        bits |= value << bitCount;
        bitCount += count;
        while (bitCount >= 32) {
            const auto word = static_cast<std::uint32_t>(bits);
            std::memcpy(pending.data() + used, &word, 4);
            used += 4;
            bits >>= 32;
            bitCount -= 32;
        }
    }

    void alignToByte() {
        while (bitCount > 0) {
            pending[used++] = static_cast<std::uint8_t>(bits);
            bits >>= 8;
            bitCount = bitCount > 8 ? bitCount - 8 : 0;
        }
        bits = 0;
    }

    void flushPending(bool force) {
        if (!used || (!force && used < flushSize)) return;
        detail::need(output.write(ByteView(pending).first(used)));
        written += used;
        used = 0;
    }

    void writeWrapper(const Bytes& bytes) {
        flushPending(true);
        detail::need(output.write(bytes));
        written += bytes.size();
    }

    void writeHeader() {
        headerDone = true;
        Bytes wrapper;
        if (options.format == DeflateFormat::Zlib) {
            wrapper.push_back(0x78);
            wrapper.push_back(options.level == DeflateLevel::Fast ? 0x01 : 0x9C);
        } else if (options.format == DeflateFormat::Gzip) {
            if (options.gzip.name.find('\0') != std::string::npos) detail::fail("deflate.gzip_name");
            const std::int64_t time = options.gzip.modifiedUnix;
            wrapper.insert(wrapper.end(), {0x1F, 0x8B, 8, static_cast<std::uint8_t>(options.gzip.name.empty() ? 0 : 8)});
            detail::append(wrapper, static_cast<std::uint32_t>(time > 0 && time <= 0xFFFFFFFF ? time : 0));
            wrapper.push_back(options.level == DeflateLevel::Fast ? 4 : 0);
            wrapper.push_back(255);
            if (!options.gzip.name.empty()) {
                const ByteView name = asBytes(options.gzip.name);
                wrapper.insert(wrapper.end(), name.begin(), name.end());
                wrapper.push_back(0);
            }
        }
        if (!wrapper.empty()) writeWrapper(wrapper);
    }

    std::uint32_t hashAt(std::size_t position) const {
        std::uint32_t value;
        std::memcpy(&value, window.data() + position, 4);
        if (options.level == DeflateLevel::Good) value &= 0xFFFFFF;
        return value * 0x9E3779B1u >> (32 - hashBits);
    }

    std::uint32_t insert(std::size_t position) {
        const std::uint32_t hash = hashAt(position);
        const std::uint32_t candidate = head[hash];
        previous[position & (historySize - 1)] = candidate;
        head[hash] = static_cast<std::uint32_t>(position);
        return candidate;
    }

    struct Match {
        std::size_t length = 0;
        std::size_t distance = 0;
    };

    Match find(std::size_t position, std::uint32_t candidate, std::size_t best, unsigned chain) const {
        Match match{best, 0};
        const std::size_t limit = std::min(maxMatch, end - position);
        if (limit <= best) return {};
        const std::uint8_t* const current = window.data() + position;
        if (best >= 8) chain /= 4;
        const auto tailAt = [](const std::uint8_t* data) {
            std::uint16_t tail;
            std::memcpy(&tail, data, 2);
            return tail;
        };
        std::uint16_t tail = tailAt(current + match.length - 1);
        while (candidate != noPosition && position - candidate <= historySize && chain--) {
            const std::uint8_t* const other = window.data() + candidate;
            if (tailAt(other + match.length - 1) == tail) {
                const std::size_t length = matchLength(current, other, limit);
                if (length > match.length) {
                    match = {length, position - candidate};
                    if (length >= niceMatch || length == limit) break;
                    tail = tailAt(current + length - 1);
                }
            }
            const std::uint32_t next = previous[candidate & (historySize - 1)];
            if (next >= candidate) break;
            candidate = next;
        }
        if (!match.distance || match.length < minMatch || (match.length == minMatch && match.distance > 4096)) return {};
        return match;
    }

    void literal(std::size_t position) {
        const std::uint8_t value = window[position];
        tokens.push_back(value);
        ++literalFrequencies[value];
        if (tokens.size() >= maxTokens) writeBlock(position + 1, false);
    }

    void matched(std::size_t position, Match match) {
        tokens.push_back(static_cast<std::uint32_t>(match.length << 16 | match.distance));
        ++literalFrequencies[257u + lengthSymbols[match.length]];
        ++distanceFrequencies[distanceSymbol(static_cast<unsigned>(match.distance))];
        if (tokens.size() >= maxTokens) writeBlock(position + match.length, false);
    }

    void compressFast(std::size_t stop) {
        std::size_t misses = 0;
        while (start < stop) {
            if (end - start < 4) {
                literal(start++);
                continue;
            }
            const Match match = find(start, insert(start), minMatch, 6);
            if (match.length) {
                misses = 0;
                matched(start, match);
                const std::size_t next = start + match.length;
                const std::size_t indexed = std::min({next, start + 16, end - 3});
                while (++start < indexed) insert(start);
                start = next;
                continue;
            }
            const std::size_t step = std::min({1 + (misses++ >> 5), std::size_t{16}, stop - start});
            for (std::size_t index = 0; index < step; ++index) literal(start++);
        }
    }

    void compressGood(std::size_t stop) {
        Match waiting;
        bool hasWaiting = false;
        while (start < stop || hasWaiting) {
            Match match;
            if (start < end && end - start >= 4) {
                const std::uint32_t candidate = insert(start);
                if (waiting.length < lazyLimit) {
                    match = find(start, candidate, std::max(waiting.length, minMatch - 1), 128);
                }
            }
            if (hasWaiting && waiting.length && match.length <= waiting.length) {
                matched(start - 1, waiting);
                const std::size_t next = start - 1 + waiting.length;
                const std::size_t indexed = std::min(next, end - std::min<std::size_t>(end, 3));
                while (++start < indexed) insert(start);
                start = next;
                hasWaiting = false;
                waiting = {};
                continue;
            }
            if (hasWaiting) literal(start - 1);
            if (start >= stop && !match.length) {
                hasWaiting = false;
                waiting = {};
                if (start < stop) continue;
                break;
            }
            waiting = match;
            hasWaiting = true;
            ++start;
        }
    }

    void compress(bool last) {
        detail::checkStop(options.stop);
        const std::size_t reserve = maxMatch + minMatch + 1;
        const std::size_t stop = last ? end : end > reserve ? end - reserve : 0;
        if (start < stop) {
            if (options.level == DeflateLevel::Fast) compressFast(stop);
            else compressGood(stop);
        }
        if (last || blockStart < start) writeBlock(start, last);
        flushPending(false);
    }

    void slide() {
        if (start <= historySize) return;
        const std::size_t shift = (start - historySize) & ~(historySize - 1);
        if (!shift) return;
        std::memmove(window.data(), window.data() + shift, end - shift);
        start -= shift;
        end -= shift;
        blockStart -= shift;
        const auto moved = static_cast<std::uint32_t>(shift);
        const auto rebase = [moved](std::uint32_t& position) {
            position = position == noPosition || position < moved ? noPosition : position - moved;
        };
        std::for_each(head.begin(), head.end(), rebase);
        std::for_each(previous.begin(), previous.end(), rebase);
    }

    void writeStored(std::size_t blockEnd, bool last) {
        std::size_t position = blockStart;
        do {
            const std::size_t count = std::min<std::size_t>(blockEnd - position, 65535);
            const bool final = last && position + count == blockEnd;
            put(final ? 1 : 0, 3);
            alignToByte();
            put(count, 16);
            put(count ^ 0xFFFF, 16);
            flushPending(true);
            detail::need(output.write(ByteView(window).subspan(position, count)));
            written += count;
            position += count;
        } while (position < blockEnd);
    }

    void writeTokens(const CodeSet& codes) {
        std::uint64_t buffer = bits;
        unsigned count = bitCount;
        std::uint8_t* target = pending.data() + used;
        const auto add = [&](std::uint64_t value, unsigned length) {
            buffer |= value << count;
            count += length;
        };
        const auto drain = [&] {
            if (count < 32) return;
            const auto word = static_cast<std::uint32_t>(buffer);
            std::memcpy(target, &word, 4);
            target += 4;
            buffer >>= 32;
            count -= 32;
        };
        for (const std::uint32_t token : tokens) {
            if (token < 256) {
                add(codes.literalCodes[token], codes.literalLengths[token]);
                drain();
                continue;
            }
            const unsigned length = token >> 16;
            const unsigned distance = token & 0xFFFF;
            const unsigned lengthSymbol = lengthSymbols[length];
            add(codes.literalCodes[257 + lengthSymbol], codes.literalLengths[257 + lengthSymbol]);
            add(length - detail::lengthBase[lengthSymbol], detail::lengthExtra[lengthSymbol]);
            drain();
            const unsigned symbol = distanceSymbol(distance);
            add(codes.distanceCodes[symbol], codes.distanceLengths[symbol]);
            add(distance - detail::distanceBase[symbol], detail::distanceExtra[symbol]);
            drain();
        }
        add(codes.literalCodes[256], codes.literalLengths[256]);
        drain();
        bits = buffer;
        bitCount = count;
        used = static_cast<std::size_t>(target - pending.data());
    }

    std::uint64_t costOf(const CodeSet& codes) const {
        std::uint64_t cost = 0;
        for (std::size_t symbol = 0; symbol < 286; ++symbol) {
            const unsigned extra = symbol > 256 ? detail::lengthExtra[symbol - 257] : 0;
            cost += std::uint64_t{literalFrequencies[symbol]} * (codes.literalLengths[symbol] + extra);
        }
        for (std::size_t symbol = 0; symbol < 30; ++symbol) {
            cost += std::uint64_t{distanceFrequencies[symbol]} * (codes.distanceLengths[symbol] + detail::distanceExtra[symbol]);
        }
        return cost;
    }

    void writeBlock(std::size_t blockEnd, bool last) {
        literalFrequencies[256] = 1;
        CodeSet dynamic;
        buildLengths(std::span(literalFrequencies).first(286), std::span(dynamic.literalLengths).first(286), 15);
        buildLengths(distanceFrequencies, dynamic.distanceLengths, 15);
        std::size_t literalCount = 286;
        while (literalCount > 257 && !dynamic.literalLengths[literalCount - 1]) --literalCount;
        std::size_t distanceCount = 30;
        while (distanceCount > 1 && !dynamic.distanceLengths[distanceCount - 1]) --distanceCount;

        std::array<std::uint8_t, 316> lengths{};
        std::copy_n(dynamic.literalLengths.begin(), literalCount, lengths.begin());
        std::copy_n(dynamic.distanceLengths.begin(), distanceCount, lengths.begin() + static_cast<std::ptrdiff_t>(literalCount));
        struct Run {
            std::uint8_t symbol;
            std::uint8_t extra;
            std::uint8_t extraBits;
        };
        std::array<Run, 316> runs;
        std::size_t runCount = 0;
        std::array<std::uint32_t, 19> runFrequencies{};
        const auto addRun = [&](unsigned symbol, std::size_t extra, unsigned extraBits) {
            runs[runCount++] = {static_cast<std::uint8_t>(symbol), static_cast<std::uint8_t>(extra),
                static_cast<std::uint8_t>(extraBits)};
            ++runFrequencies[symbol];
        };
        for (std::size_t position = 0; position < literalCount + distanceCount;) {
            const std::uint8_t value = lengths[position];
            std::size_t count = 1;
            while (position + count < literalCount + distanceCount && lengths[position + count] == value) ++count;
            position += count;
            if (!value) {
                while (count >= 11) {
                    const std::size_t part = std::min<std::size_t>(count, 138);
                    addRun(18, part - 11, 7);
                    count -= part;
                }
                if (count >= 3) {
                    addRun(17, count - 3, 3);
                    count = 0;
                }
            } else {
                addRun(value, 0, 0);
                --count;
                while (count >= 3) {
                    const std::size_t part = std::min<std::size_t>(count, 6);
                    addRun(16, part - 3, 2);
                    count -= part;
                }
            }
            while (count--) addRun(value, 0, 0);
        }
        std::array<std::uint8_t, 19> runLengths{};
        std::array<std::uint16_t, 19> runCodes{};
        buildLengths(runFrequencies, runLengths, 7);
        std::size_t orderCount = 19;
        while (orderCount > 4 && !runLengths[detail::codeLengthOrder[orderCount - 1]]) --orderCount;

        std::uint64_t dynamicCost = 17 + 3 * orderCount + costOf(dynamic);
        for (std::size_t index = 0; index < runCount; ++index) dynamicCost += runLengths[runs[index].symbol] + runs[index].extraBits;
        const std::uint64_t fixedCost = 3 + costOf(fixedSet());
        const std::uint64_t size = blockEnd - blockStart;
        const std::uint64_t storedCost = size * 8 + (size / 65535 + 1) * 40 + 8;

        if (storedCost <= std::min(dynamicCost, fixedCost)) {
            writeStored(blockEnd, last);
        } else if (fixedCost <= dynamicCost) {
            put(last ? 3 : 2, 3);
            writeTokens(fixedSet());
        } else {
            buildCodes(dynamic.literalLengths, dynamic.literalCodes);
            buildCodes(dynamic.distanceLengths, dynamic.distanceCodes);
            buildCodes(runLengths, runCodes);
            put(last ? 5 : 4, 3);
            put(literalCount - 257, 5);
            put(distanceCount - 1, 5);
            put(orderCount - 4, 4);
            for (std::size_t index = 0; index < orderCount; ++index) put(runLengths[detail::codeLengthOrder[index]], 3);
            for (std::size_t index = 0; index < runCount; ++index) {
                put(runCodes[runs[index].symbol], runLengths[runs[index].symbol]);
                put(runs[index].extra, runs[index].extraBits);
            }
            writeTokens(dynamic);
        }
        blockStart = blockEnd;
        tokens.clear();
        literalFrequencies.fill(0);
        distanceFrequencies.fill(0);
        flushPending(false);
    }

    void write(ByteView bytes) {
        if (finished) detail::fail("deflate.finished");
        if (!headerDone) writeHeader();
        if (options.format == DeflateFormat::Zlib) adler.update(bytes);
        if (options.format == DeflateFormat::Gzip) crc.update(bytes);
        consumed += bytes.size();
        const std::size_t capacity = window.size() - 8;
        while (!bytes.empty()) {
            if (end == capacity) {
                compress(false);
                slide();
            }
            const std::size_t count = std::min(bytes.size(), capacity - end);
            std::memcpy(window.data() + end, bytes.data(), count);
            end += count;
            bytes = bytes.subspan(count);
        }
    }

    void finish() {
        if (finished) detail::fail("deflate.finished");
        if (!headerDone) writeHeader();
        compress(true);
        alignToByte();
        Bytes wrapper;
        if (options.format == DeflateFormat::Zlib) {
            const std::uint32_t value = adler.value();
            for (int shift = 24; shift >= 0; shift -= 8) wrapper.push_back(static_cast<std::uint8_t>(value >> shift));
        } else if (options.format == DeflateFormat::Gzip) {
            detail::append(wrapper, crc.value());
            detail::append(wrapper, static_cast<std::uint32_t>(consumed));
        }
        writeWrapper(wrapper);
        finished = true;
    }

    template<class Function>
    Status run(Function&& function) {
        if (failure) return *failure;
        Status status = detail::guarded(std::forward<Function>(function));
        if (!status) failure = status.error();
        return status;
    }
};

DeflateSink::DeflateSink(ByteSink& output, DeflateOptions options)
    : state_(std::make_unique<State>(output, std::move(options))) {}

DeflateSink::~DeflateSink() = default;

Status DeflateSink::write(ByteView bytes) {
    return state_->run([&] { state_->write(bytes); });
}

Status DeflateSink::finish() {
    return state_->run([&] { state_->finish(); });
}

std::uint64_t DeflateSink::produced() const {
    return state_->written + state_->used;
}

Result<Bytes> deflate(ByteView input, const DeflateOptions& options) {
    return detail::guarded([&] {
        MemorySink sink(std::numeric_limits<std::size_t>::max());
        DeflateSink deflater(sink, options);
        detail::need(deflater.write(input));
        detail::need(deflater.finish());
        return sink.take();
    });
}

}
