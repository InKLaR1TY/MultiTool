#pragma once

#include "result.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <stop_token>
#include <string_view>
#include <vector>

namespace mt::formats {

using Bytes = std::vector<std::uint8_t>;
using ByteView = std::span<const std::uint8_t>;

ByteView asBytes(std::string_view text);
std::string_view asText(ByteView bytes);

class ByteSource {
public:
    virtual ~ByteSource() = default;
    virtual Result<std::size_t> read(std::span<std::uint8_t> buffer) = 0;
};

class ByteSink {
public:
    virtual ~ByteSink() = default;
    virtual Status write(ByteView bytes) = 0;
};

class SeekableSink : public ByteSink {
public:
    virtual Status patch(std::uint64_t offset, ByteView bytes) = 0;
};

class RandomAccess {
public:
    virtual ~RandomAccess() = default;
    virtual std::uint64_t size() const = 0;
    virtual Status readAt(std::uint64_t offset, std::span<std::uint8_t> buffer) = 0;
};

class MemorySource final : public ByteSource {
public:
    explicit MemorySource(ByteView bytes) : rest_(bytes) {}
    Result<std::size_t> read(std::span<std::uint8_t> buffer) override;

private:
    ByteView rest_;
};

class MemoryFile final : public RandomAccess {
public:
    explicit MemoryFile(Bytes bytes) : bytes_(std::move(bytes)) {}
    std::uint64_t size() const override { return bytes_.size(); }
    Status readAt(std::uint64_t offset, std::span<std::uint8_t> buffer) override;

private:
    Bytes bytes_;
};

class MemorySink final : public SeekableSink {
public:
    explicit MemorySink(std::uint64_t maxBytes) : maxBytes_(maxBytes) {}
    Status write(ByteView bytes) override;
    Status patch(std::uint64_t offset, ByteView bytes) override;
    const Bytes& bytes() const { return bytes_; }
    Bytes take() { return std::move(bytes_); }

private:
    Bytes bytes_;
    std::uint64_t maxBytes_;
};

class InputFile final : public ByteSource, public RandomAccess {
public:
    static Result<std::unique_ptr<InputFile>> open(const std::filesystem::path& path);
    ~InputFile() override;
    Result<std::size_t> read(std::span<std::uint8_t> buffer) override;
    Status readAt(std::uint64_t offset, std::span<std::uint8_t> buffer) override;
    std::uint64_t size() const override;
    Result<std::int64_t> modifiedUnix() const;

private:
    struct State;
    explicit InputFile(std::unique_ptr<State> state);
    std::unique_ptr<State> state_;
};

class OutputFile final : public SeekableSink {
public:
    static Result<std::unique_ptr<OutputFile>> create(const std::filesystem::path& target);
    ~OutputFile() override;
    Status write(ByteView bytes) override;
    Status patch(std::uint64_t offset, ByteView bytes) override;
    Status setModifiedTime(std::int64_t unixSeconds);
    Result<std::filesystem::path> commit();

private:
    struct State;
    explicit OutputFile(std::unique_ptr<State> state);
    std::unique_ptr<State> state_;
};

Result<std::uint64_t> copyAll(ByteSource& source, ByteSink& sink, std::stop_token stop = {},
    const std::function<void(std::uint64_t)>& progress = {});
Result<Bytes> readAll(ByteSource& source, std::uint64_t maxBytes);
Result<Bytes> readFileBytes(const std::filesystem::path& path, std::uint64_t maxBytes);
std::filesystem::path longPath(const std::filesystem::path& path);

}
