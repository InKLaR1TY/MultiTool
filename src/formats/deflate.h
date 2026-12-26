#pragma once

#include "io.h"

#include <stop_token>
#include <string>

namespace mt::formats {

enum class DeflateFormat { Raw, Zlib, Gzip };
enum class DeflateLevel { Fast, Good };

struct GzipHeader {
    std::string name;
    std::int64_t modifiedUnix = 0;
};

struct InflateOptions {
    std::uint64_t maxOutput = 0;
    DeflateFormat format = DeflateFormat::Zlib;
    std::stop_token stop;
};

struct DeflateOptions {
    DeflateFormat format = DeflateFormat::Zlib;
    DeflateLevel level = DeflateLevel::Good;
    GzipHeader gzip;
    std::stop_token stop;
};

Result<Bytes> inflate(ByteView input, const InflateOptions& options);
Result<Bytes> deflate(ByteView input, const DeflateOptions& options);

class InflateSource final : public ByteSource {
public:
    InflateSource(ByteSource& input, InflateOptions options);
    ~InflateSource() override;
    InflateSource(const InflateSource&) = delete;
    InflateSource& operator=(const InflateSource&) = delete;

    Result<std::size_t> read(std::span<std::uint8_t> buffer) override;
    std::uint64_t consumed() const;
    std::uint64_t produced() const;
    const GzipHeader& gzipHeader() const;

private:
    struct State;
    std::unique_ptr<State> state_;
};

class DeflateSink final : public ByteSink {
public:
    DeflateSink(ByteSink& output, DeflateOptions options);
    ~DeflateSink() override;
    DeflateSink(const DeflateSink&) = delete;
    DeflateSink& operator=(const DeflateSink&) = delete;

    Status write(ByteView bytes) override;
    Status finish();
    std::uint64_t produced() const;

private:
    struct State;
    std::unique_ptr<State> state_;
};

class Crc32 {
public:
    void update(ByteView bytes);
    std::uint32_t value() const { return ~state_; }

private:
    std::uint32_t state_ = 0xFFFFFFFF;
};

class Adler32 {
public:
    void update(ByteView bytes);
    std::uint32_t value() const { return high_ << 16 | low_; }

private:
    std::uint32_t low_ = 1;
    std::uint32_t high_ = 0;
};

std::uint32_t crc32(ByteView bytes);
std::uint32_t adler32(ByteView bytes);

}
