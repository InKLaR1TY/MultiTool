#include "formats/deflate.h"

#include "support.h"

#include <algorithm>
#include <cstdio>

using namespace mt::formats;
using namespace mt::formats::test;

namespace {

Bytes hex(std::string_view text) {
    Bytes bytes;
    const auto digit = [](char letter) { return letter <= '9' ? letter - '0' : letter - 'a' + 10; };
    for (std::size_t index = 0; index + 1 < text.size(); index += 2) {
        bytes.push_back(static_cast<std::uint8_t>(digit(text[index]) * 16 + digit(text[index + 1])));
    }
    return bytes;
}

Bytes makeText(std::size_t size, std::uint64_t seed) {
    static const char* const words[] = {"the ", "conversion ", "file ", "table ", "\xD1\x84\xD0\xB0\xD0\xB9\xD0\xBB ", "of ", "<w:t>", "</w:t>",
        "and ", "document ", "is ", "row=\"", "\" ", "\r\n", "2026", ", ", "archive ", "0.25 ", "size ", "in "};
    Random random(seed);
    Bytes bytes;
    while (bytes.size() < size) {
        const std::string_view word = words[std::min(random.below(20), random.below(20))];
        bytes.insert(bytes.end(), word.begin(), word.end());
        if (random.below(4) == 0) bytes.push_back(static_cast<std::uint8_t>('a' + random.below(26)));
    }
    bytes.resize(size);
    return bytes;
}

Bytes makeNoise(std::size_t size, std::uint64_t seed) {
    Random random(seed);
    Bytes bytes(size);
    for (auto& byte : bytes) byte = static_cast<std::uint8_t>(random.next());
    return bytes;
}

void roundTrip(const Bytes& bytes, DeflateFormat format, DeflateLevel level) {
    const Bytes packed = ok(deflate(bytes, {.format = format, .level = level}));
    MT_CHECK(packed.size() <= bytes.size() + bytes.size() / 1000 + 64);
    MT_CHECK(ok(inflate(packed, {.maxOutput = bytes.size(), .format = format})) == bytes);
}

class SlowSource final : public ByteSource {
public:
    SlowSource(ByteView bytes, std::uint64_t seed) : inner_(bytes), random_(seed) {}
    Result<std::size_t> read(std::span<std::uint8_t> buffer) override {
        return inner_.read(buffer.first(std::min<std::size_t>(buffer.size(), 1 + random_.below(9))));
    }

private:
    MemorySource inner_;
    Random random_;
};

}

MT_TEST(checksum_vectors) {
    MT_EQ(crc32(asBytes("123456789")), 0xCBF43926u);
    MT_EQ(crc32({}), 0u);
    MT_EQ(adler32(asBytes("Wikipedia")), 0x11E60398u);
    const Bytes noise = makeNoise(100000, 3);
    Crc32 crc;
    Adler32 adler;
    for (std::size_t position = 0; position < noise.size();) {
        const std::size_t count = std::min<std::size_t>(noise.size() - position, 1 + position % 977);
        crc.update(ByteView(noise).subspan(position, count));
        adler.update(ByteView(noise).subspan(position, count));
        position += count;
    }
    MT_EQ(crc.value(), crc32(noise));
    MT_EQ(adler.value(), adler32(noise));
}

MT_TEST(inflate_known_vectors) {
    MT_CHECK(asText(ok(inflate(hex("789ccb48cdc9c95728cf2fca4901001a0b045d"), {.maxOutput = 100}))) == "hello world");
    MT_CHECK(asText(ok(inflate(hex("4b4c4a0600"), {.maxOutput = 3, .format = DeflateFormat::Raw}))) == "abc");
    MT_CHECK(asText(ok(inflate(hex("010300fcff616263"), {.maxOutput = 3, .format = DeflateFormat::Raw}))) == "abc");
    MT_CHECK(ok(inflate(hex("0300"), {.maxOutput = 0, .format = DeflateFormat::Raw})).empty());
}

MT_TEST(inflate_python_files) {
    const Bytes text = fixtureBytes(L"sample.txt");
    MT_CHECK(ok(inflate(fixtureBytes(L"sample.gz"), {.maxOutput = text.size(), .format = DeflateFormat::Gzip})) == text);
    MT_CHECK(ok(inflate(fixtureBytes(L"sample1.zz"), {.maxOutput = text.size()})) == text);
    MT_CHECK(ok(inflate(fixtureBytes(L"sample9.zz"), {.maxOutput = text.size()})) == text);
    const Bytes packed = fixtureBytes(L"sample.gz");
    MemorySource source(packed);
    InflateSource inflater(source, {.maxOutput = 1u << 20, .format = DeflateFormat::Gzip});
    MT_CHECK(ok(readAll(inflater, 1u << 20)) == text);
    MT_EQ(inflater.gzipHeader().name, "sample.txt");
    MT_EQ(inflater.gzipHeader().modifiedUnix, 1700000000);
    MT_EQ(inflater.consumed(), packed.size());
    Bytes doubled = packed;
    doubled.insert(doubled.end(), packed.begin(), packed.end());
    doubled.insert(doubled.end(), 100, std::uint8_t{0});
    MT_EQ(ok(inflate(doubled, {.maxOutput = 1u << 20, .format = DeflateFormat::Gzip})).size(), text.size() * 2);
}

MT_TEST(deflate_round_trips) {
    for (const DeflateFormat format : {DeflateFormat::Raw, DeflateFormat::Zlib, DeflateFormat::Gzip}) {
        for (const DeflateLevel level : {DeflateLevel::Fast, DeflateLevel::Good}) {
            for (const std::size_t size : {0, 1, 2, 3, 4, 5, 257, 258, 259, 65535, 65536, 294650, 294912, 700001}) {
                roundTrip(makeText(size, size + 1), format, level);
            }
            roundTrip(makeNoise(300000, 9), format, level);
            roundTrip(Bytes(1000000, std::uint8_t{7}), format, level);
            Bytes far = makeNoise(32768, 11);
            const Bytes once = far;
            for (int copy = 0; copy < 12; ++copy) far.insert(far.end(), once.begin(), once.end());
            roundTrip(far, format, level);
            const std::size_t size = ok(deflate(far, {.level = level})).size();
            MT_CHECK(size < (level == DeflateLevel::Good ? 40000u : 80000u));
        }
    }
    const Bytes text = makeText(1000000, 5);
    const std::size_t fast = ok(deflate(text, {.level = DeflateLevel::Fast})).size();
    const std::size_t good = ok(deflate(text, {.level = DeflateLevel::Good})).size();
    MT_CHECK(good < fast);
    MT_CHECK(fast < text.size() / 2);
}

MT_TEST(deflate_skewed_frequencies) {
    Bytes bytes;
    std::size_t first = 1;
    std::size_t second = 1;
    for (unsigned symbol = 0; symbol < 22; ++symbol) {
        bytes.insert(bytes.end(), first, static_cast<std::uint8_t>(symbol));
        const std::size_t next = first + second;
        first = second;
        second = next;
    }
    Random random(4);
    for (std::size_t index = bytes.size(); index > 1; --index) {
        std::swap(bytes[index - 1], bytes[random.below(static_cast<std::uint32_t>(index))]);
    }
    roundTrip(bytes, DeflateFormat::Raw, DeflateLevel::Good);
    roundTrip(bytes, DeflateFormat::Raw, DeflateLevel::Fast);
}

MT_TEST(deflate_small_pieces) {
    const Bytes text = makeText(400000, 21);
    MemorySink sink(1u << 24);
    DeflateSink deflater(sink, {.format = DeflateFormat::Gzip, .gzip = {"\xD0\xB0.txt", 1234567}});
    Random random(2);
    for (std::size_t position = 0; position < text.size();) {
        const std::size_t count = std::min<std::size_t>(text.size() - position, random.below(5000));
        ok(deflater.write(ByteView(text).subspan(position, count)));
        position += count;
    }
    ok(deflater.finish());
    MT_EQ(deflater.produced(), sink.bytes().size());
    MT_EQ(failure(deflater.finish()), "deflate.finished");
    SlowSource slow(sink.bytes(), 8);
    InflateSource inflater(slow, {.maxOutput = text.size(), .format = DeflateFormat::Gzip});
    Bytes result;
    std::uint8_t piece[777];
    while (const std::size_t count = ok(inflater.read(piece))) result.insert(result.end(), piece, piece + count);
    MT_CHECK(result == text);
    MT_EQ(inflater.gzipHeader().name, "\xD0\xB0.txt");
    MT_EQ(inflater.gzipHeader().modifiedUnix, 1234567);
}

MT_TEST(inflate_rejects_bad_input) {
    const DeflateFormat raw = DeflateFormat::Raw;
    MT_EQ(failure(inflate({}, {.maxOutput = 10})), "truncated");
    MT_EQ(failure(inflate(hex("07"), {.maxOutput = 10, .format = raw})), "deflate.corrupt");
    MT_EQ(failure(inflate(hex("010300fcfe616263"), {.maxOutput = 10, .format = raw})), "deflate.corrupt");
    MT_EQ(failure(inflate(hex("010300fcff6162"), {.maxOutput = 10, .format = raw})), "truncated");
    MT_EQ(failure(inflate(hex("4b4c4a"), {.maxOutput = 10, .format = raw})), "truncated");
    MT_EQ(failure(inflate(hex("4b041200"), {.maxOutput = 1000, .format = raw})), "deflate.corrupt");
    MT_EQ(failure(inflate(hex("7801"), {.maxOutput = 10})), "truncated");
    MT_EQ(failure(inflate(hex("1234"), {.maxOutput = 10})), "deflate.corrupt");
    Bytes packed = ok(deflate(makeText(5000, 1), {}));
    MT_EQ(failure(inflate(packed, {.maxOutput = 4999})), "too_large");
    MT_EQ(failure(inflate(packed, {})), "too_large");
    packed.back() ^= 1;
    MT_EQ(failure(inflate(packed, {.maxOutput = 5000})), "checksum");
    for (std::size_t size = 0; size + 1 < packed.size(); ++size) {
        MT_EQ(failure(inflate(ByteView(packed).first(size), {.maxOutput = 5000})), "truncated");
    }
}

MT_TEST(inflate_limits_bombs_and_stops) {
    const Bytes bomb = ok(deflate(Bytes(50000000, std::uint8_t{0}), {}));
    MT_CHECK(bomb.size() < 60000);
    MT_EQ(failure(inflate(bomb, {.maxOutput = 1000000})), "too_large");
    std::stop_source stop;
    stop.request_stop();
    MT_CHECK(inflate(bomb, {.maxOutput = 100000000, .stop = stop.get_token()}).cancelled());
    MT_CHECK(deflate(bomb, {.stop = stop.get_token()}).cancelled());
}

MT_TEST(fuzz_inflate) {
    std::vector<Bytes> seeds{fixtureBytes(L"sample.gz"), fixtureBytes(L"sample9.zz")};
    seeds.push_back(ok(deflate(makeText(3000, 7), {.format = DeflateFormat::Raw})));
    seeds.push_back(ok(deflate(makeNoise(500, 7), {.format = DeflateFormat::Raw})));
    Random random(1001);
    unsigned good = 0;
    for (unsigned round = 0; round < fuzzRounds(40000); ++round) {
        Bytes bytes = round % 8 ? seeds[random.below(4)] : makeNoise(1 + random.below(200), round);
        mutate(bytes, random);
        const auto format = static_cast<DeflateFormat>(random.below(3));
        if (inflate(bytes, {.maxOutput = 200000, .format = format})) ++good;
    }
    MT_CHECK(good > 0);
}

MT_TEST(fuzz_deflate_round_trip) {
    Random random(1002);
    for (unsigned round = 0; round < fuzzRounds(1500); ++round) {
        Bytes bytes;
        const std::size_t size = random.below(60000);
        while (bytes.size() < size) {
            switch (random.below(4)) {
            case 0: bytes.insert(bytes.end(), random.below(700), static_cast<std::uint8_t>(random.next())); break;
            case 1: for (unsigned left = random.below(300); left; --left) bytes.push_back(static_cast<std::uint8_t>(random.next())); break;
            case 2: for (unsigned left = random.below(600); left; --left) bytes.push_back(static_cast<std::uint8_t>('a' + random.below(3))); break;
            default:
                if (bytes.empty()) break;
                const std::size_t from = random.below(static_cast<std::uint32_t>(bytes.size()));
                for (std::size_t index = 0, count = random.below(500); index < count; ++index) bytes.push_back(bytes[from + index]);
            }
        }
        roundTrip(bytes, static_cast<DeflateFormat>(round % 3), round % 2 ? DeflateLevel::Fast : DeflateLevel::Good);
    }
}

MT_TEST(speed_deflate) {
#ifdef NDEBUG
    const Bytes text = makeText(32000000, 77);
#else
    const Bytes text = makeText(2000000, 77);
#endif
    Bytes fast;
    Bytes good;
    const double fastSpeed = measureMegabytesPerSecond(text.size(), [&] { fast = ok(deflate(text, {.level = DeflateLevel::Fast})); }, 2);
    const double goodSpeed = measureMegabytesPerSecond(text.size(), [&] { good = ok(deflate(text, {.level = DeflateLevel::Good})); }, 2);
    const double inflateSpeed = measureMegabytesPerSecond(text.size(), [&] { ok(inflate(good, {.maxOutput = text.size()})); });
    const double crcSpeed = measureMegabytesPerSecond(text.size(), [&] { MT_CHECK(crc32(text) != 1); });
    std::printf("SPEED inflate %.0f MB/s, deflate fast %.0f MB/s ratio %.2f, good %.0f MB/s ratio %.2f, crc32 %.0f MB/s\n",
        inflateSpeed, fastSpeed, static_cast<double>(text.size()) / static_cast<double>(fast.size()), goodSpeed,
        static_cast<double>(text.size()) / static_cast<double>(good.size()), crcSpeed);
#ifdef NDEBUG
    MT_CHECK(inflateSpeed >= 100);
#endif
}
