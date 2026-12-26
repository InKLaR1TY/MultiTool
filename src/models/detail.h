#pragma once

#include "models.h"

#include <algorithm>
#include <bit>
#include <charconv>
#include <cmath>
#include <istream>
#include <limits>
#include <ostream>
#include <span>
#include <type_traits>
#include <utility>

namespace mt::models::detail {

constexpr std::size_t maxBytes = std::size_t{1} << 30;
constexpr std::size_t maxLine = 64 * 1024;
constexpr std::size_t maxName = 1024;
constexpr std::size_t maxItems = 10'000'000;
constexpr std::size_t maxVertices = 3 * maxItems;
constexpr std::size_t maxNames = 16'384;
constexpr std::size_t maxPolygon = 128;

enum class Error { invalid, unsupported, limit, io, cancelled, reference, empty };

inline void require(bool condition, Error error = Error::invalid) {
    if (!condition) throw error;
}

struct Work {
    std::stop_token stop;
    std::vector<std::string_view> notices;
    std::size_t sideBytes = 0;
    std::size_t polygonWork = 0;
    const Progress* progress = nullptr;

    void check() const { require(!stop.stop_requested(), Error::cancelled); }
    void notice(std::string_view key) {
        if (std::ranges::find(notices, key) == notices.end()) notices.push_back(key);
    }
    void report(std::uint64_t done, std::uint64_t total = 0) const {
        check();
        if (progress && *progress) (*progress)(done, total);
        check();
    }
};

std::string_view errorKey(Error error);

template<class Operation>
Status run(std::stop_token stop, const Progress& progress, Operation operation) noexcept {
    try {
        Work work{stop, {}, 0, 0, &progress};
        work.check();
        operation(work);
        return {{}, std::move(work.notices)};
    } catch (Error error) {
        return {errorKey(error), {}};
    } catch (const std::bad_alloc&) {
        return {errorKey(Error::limit), {}};
    } catch (...) {
        return {errorKey(Error::io), {}};
    }
}

std::string load(std::istream& stream, Work& work);
std::optional<std::string> loadSide(const std::filesystem::path& root, std::string_view reference,
                                    bool uri, Work& work, bool optional = false);
bool safeReference(std::string_view reference);
bool validUtf8(std::string_view text);
std::string_view trim(std::string_view text);
std::string_view take(std::string_view& text);
std::string_view line(std::string_view& text);
std::string_view textInput(std::string_view text);
void validateName(std::string_view name);
void parseMetadata(std::string_view text, Mesh& mesh);
void putMetadata(std::ostream& out, const Mesh& mesh, std::string_view prefix);
void lostGroups(const Mesh& mesh, Work& work);
void lostMaterials(const Mesh& mesh, Work& work);
void triangulate(Mesh& mesh, std::span<const std::uint32_t> polygon, const Triangle& metadata, Work& work);
Vec3 faceNormal(const Vec3& a, const Vec3& b, const Vec3& c);
double meters(Unit unit);

template<class Number>
Number number(std::string_view token) {
    if (token.starts_with('+')) token.remove_prefix(1);
    Number value{};
    require(!token.empty());
    const auto result = std::from_chars(token.data(), token.data() + token.size(), value);
    require(result.ec == std::errc{} && result.ptr == token.data() + token.size());
    if constexpr (std::is_floating_point_v<Number>) require(std::isfinite(value));
    return value;
}

template<std::size_t Size>
std::array<double, Size> numbers(std::string_view& text) {
    std::array<double, Size> result{};
    for (auto& value : result) value = number<double>(take(text));
    return result;
}

template<std::size_t Size>
bool finite(const std::array<double, Size>& values) {
    return std::ranges::all_of(values, [](double value) { return std::isfinite(value); });
}

template<std::size_t Size>
bool colorRange(const std::array<double, Size>& values) {
    return std::ranges::all_of(values, [](double value) { return value >= 0 && value <= 1; });
}

template<class Item>
std::uint32_t append(std::vector<Item>& items, Item item, std::size_t limit = maxItems) {
    require(items.size() < limit, Error::limit);
    const auto index = static_cast<std::uint32_t>(items.size());
    items.push_back(std::move(item));
    return index;
}

template<class UInt>
UInt binaryUnsigned(std::string_view bytes, bool big = false) {
    std::uint64_t value = 0;
    for (std::size_t i = 0; i < sizeof(UInt); ++i) {
        const auto index = big ? i : sizeof(UInt) - i - 1;
        value = (value << 8) | static_cast<unsigned char>(bytes[index]);
    }
    return static_cast<UInt>(value);
}

std::string_view bytes(std::string_view& input, std::size_t count);
float float32(double value);
void putNumber(std::ostream& out, double value);
void putIndex(std::ostream& out, std::uint32_t value);
void emit(std::ostream& out, std::string_view bytes);

template<class UInt>
void putBinary(std::ostream& out, UInt value, bool big = false) {
    std::array<char, sizeof(UInt)> bytes{};
    auto remaining = static_cast<std::uint64_t>(value);
    for (std::size_t i = 0; i < sizeof(UInt); ++i) {
        const auto index = big ? sizeof(UInt) - i - 1 : i;
        bytes[index] = static_cast<char>(remaining & 0xff);
        remaining >>= 8;
    }
    emit(out, {bytes.data(), bytes.size()});
}

template<std::size_t Size>
void putNumbers(std::ostream& out, const std::array<double, Size>& values) {
    for (double value : values) {
        emit(out, " ");
        putNumber(out, value);
    }
}

Mesh readStl(Format format, std::istream& input, Work& work);
Mesh readObj(std::string_view input, const ReadOptions& options, Work& work);
Mesh readPly(Format format, std::string_view input, Work& work);
Mesh readGltf(Format format, std::string_view input, const ReadOptions& options, Work& work);
Mesh readThreeMf(std::string_view input, Work& work);
void writeStl(Format format, const Mesh& mesh, std::ostream& out, Work& work);
void writeObj(const Mesh& mesh, std::ostream& out, const WriteOptions& options, Work& work);
void writePly(Format format, const Mesh& mesh, std::ostream& out, Work& work);
void writeGltf(Format format, const Mesh& mesh, std::ostream& out, Work& work);
void writeThreeMf(const Mesh& mesh, std::ostream& out, Work& work);

}
