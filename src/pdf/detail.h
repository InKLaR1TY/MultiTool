#pragma once

#include "shared/temp_marker.h"
#include "pdf.h"
#include "shared/win_handle.h"

#include <cstdint>
#include <utility>

namespace mt::pdf::detail {

using Path = std::filesystem::path;
using Paths = std::vector<Path>;
inline constexpr std::uint64_t maxInput = 1ull << 30;
inline constexpr std::uint64_t maxOutput = 2ull << 30;
inline constexpr int maxPages = 10000;
inline constexpr int maxFiles = 10000;
inline constexpr int maxSide = 32768;
inline constexpr std::uint64_t maxPixels = 64'000'000;
inline constexpr double maxPoints = 14400;

struct Issue {
    std::string_view key;
};

[[noreturn]] inline void fail(std::string_view key) { throw Issue{key}; }
inline void require(bool condition, std::string_view key) {
    if (!condition) fail(key);
}

void check(const Control& control);
void report(const Control& control, std::string_view stage, std::size_t done, std::size_t total);
bool interrupted(const Control& control) noexcept;

template<class Value, class Work>
Result<Value> guarded(const Control& control, Work&& work) noexcept {
    try {
        check(control);
        Result<Value> result;
        work(result);
        return result;
    } catch (const Issue& issue) {
        return {{}, issue.key, {}};
    } catch (const std::bad_alloc&) {
        return {{}, "error.pdf.memory", {}};
    } catch (...) {
        return {{}, "error.pdf.failed", {}};
    }
}

Path fullPath(const Path& path);
std::string utf8(std::wstring_view value);
std::wstring wide(std::string_view value);
std::uint64_t fileSize(HANDLE file);
WinHandle openInput(const Path& path, std::uint64_t limit = maxInput);
void copyInput(HANDLE source, const Path& target, const Control& control);
void appendCodePoint(std::string& output, unsigned codePoint);

std::vector<int> selectPages(int count, std::span<const Range> ranges);
void validateSize(const PageSize& size);
void validateRaster(int width, int height);
Path numbered(std::wstring_view prefix, int index, std::wstring_view extension);

class Outputs {
public:
    explicit Outputs(const Path& directory);
    ~Outputs();
    Outputs(const Outputs&) = delete;
    Outputs& operator=(const Outputs&) = delete;
    Path add(const Path& filename);
    void account(const Path& file);
    Paths commit(const Control& control);

private:
    struct Entry {
        Path temporary;
        Path target;
    };

    Path directory_;
    Path staging_;
    TempMarker marker_;
    std::vector<Entry> entries_;
    std::uint64_t bytes_ = 0;
};

}
