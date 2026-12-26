#pragma once

#include "formats/io.h"
#include "test.h"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <iostream>
#include <string>

namespace mt::formats::test {

class Random {
public:
    explicit Random(std::uint64_t seed) : state_(seed * 0x9E3779B97F4A7C15 + 1) {}
    std::uint32_t next() {
        state_ ^= state_ << 13;
        state_ ^= state_ >> 7;
        state_ ^= state_ << 17;
        return static_cast<std::uint32_t>(state_ >> 16);
    }
    std::uint32_t below(std::uint32_t limit) { return limit ? next() % limit : 0; }

private:
    std::uint64_t state_;
};

class TemporaryFolder {
public:
    TemporaryFolder();
    ~TemporaryFolder();
    TemporaryFolder(const TemporaryFolder&) = delete;
    TemporaryFolder& operator=(const TemporaryFolder&) = delete;
    const std::filesystem::path& path() const { return path_; }

private:
    std::filesystem::path path_;
};

std::filesystem::path fixture(std::wstring_view name);
Bytes fixtureBytes(std::wstring_view name);
std::string fixtureText(std::wstring_view name);
void writeFile(const std::filesystem::path& path, ByteView bytes);
void mutate(Bytes& bytes, Random& random);
int runProgram(const std::wstring& commandLine, const std::filesystem::path& directory);
std::filesystem::path systemProgram(std::wstring_view name);
double measureMegabytesPerSecond(std::uint64_t bytes, const std::function<void()>& work, int rounds = 5);
unsigned fuzzRounds(unsigned release);

bool same(std::string_view actual, std::string_view expected);

template<class Value>
Value ok(Result<Value> result) {
    if (!result) std::cerr << result.error().key << ": " << result.error().detail << '\n';
    MT_CHECK(result);
    return std::move(*result);
}

inline void ok(Status result) {
    if (!result) std::cerr << result.error().key << ": " << result.error().detail << '\n';
    MT_CHECK(result);
}

template<class Value>
std::string failure(const Result<Value>& result) {
    if (result) return "success";
    const std::string prefix = "error.formats.";
    return result.error().key.starts_with(prefix) ? result.error().key.substr(prefix.size()) : result.error().key;
}

}

#define MT_SAME(actual, expected) MT_CHECK(::mt::formats::test::same(actual, expected))
