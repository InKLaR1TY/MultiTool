#pragma once

#include "document.h"

namespace mt::documents::legacy {

using formats::ByteView;
using formats::Bytes;

inline constexpr std::uint64_t fileLimit = 256ull << 20;
inline constexpr std::size_t streamLimit = 128u << 20;
inline constexpr std::size_t textLimit = 8u << 20;
inline constexpr std::size_t countLimit = 250000;
inline constexpr std::size_t depthLimit = 64;

struct Failure { Error error; };

[[noreturn]] inline void fail(std::string_view key) {
    throw Failure{{std::string(key), {}}};
}

inline void checkStop(std::stop_token stop) {
    if (stop.stop_requested()) fail(formats::cancelledKey);
}

inline bool fits(ByteView bytes, std::size_t at, std::size_t length) {
    return at <= bytes.size() && length <= bytes.size() - at;
}

inline ByteView slice(ByteView bytes, std::size_t at, std::size_t length, std::string_view error) {
    if (!fits(bytes, at, length)) fail(error);
    return bytes.subspan(at, length);
}

inline std::uint16_t u16(ByteView bytes, std::size_t at) {
    return static_cast<std::uint16_t>(bytes[at] | (std::uint16_t{bytes[at + 1]} << 8));
}

inline std::uint32_t u32(ByteView bytes, std::size_t at) {
    return u16(bytes, at) | (std::uint32_t{u16(bytes, at + 2)} << 16);
}

inline std::uint64_t u64(ByteView bytes, std::size_t at) {
    return u32(bytes, at) | (std::uint64_t{u32(bytes, at + 4)} << 32);
}

inline void appendUtf8(std::string& text, char32_t code) {
    if (code < 0x80) text += static_cast<char>(code);
    else if (code < 0x800) text.append({static_cast<char>(0xC0 | (code >> 6)), static_cast<char>(0x80 | (code & 63))});
    else if (code < 0x10000) text.append({static_cast<char>(0xE0 | (code >> 12)), static_cast<char>(0x80 | ((code >> 6) & 63)),
        static_cast<char>(0x80 | (code & 63))});
    else text.append({static_cast<char>(0xF0 | (code >> 18)), static_cast<char>(0x80 | ((code >> 12) & 63)),
        static_cast<char>(0x80 | ((code >> 6) & 63)), static_cast<char>(0x80 | (code & 63))});
}

template<class Value>
Value take(Result<Value> result) {
    if (!result) throw Failure{result.error()};
    return *std::move(result);
}

}
