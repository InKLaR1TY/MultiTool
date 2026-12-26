#pragma once

#include "io.h"

#include <exception>
#include <new>
#include <stop_token>
#include <string>
#include <type_traits>

namespace mt::formats::detail {

struct Failure {
    Error error;
};

[[noreturn]] inline void fail(std::string_view key, std::string detail = {}) {
    throw Failure{{std::string("error.formats.").append(key), std::move(detail)}};
}

inline void checkStop(const std::stop_token& stop) {
    if (stop.stop_requested()) fail("cancelled");
}

template<class Value>
Value need(Result<Value> result) {
    if (!result) throw Failure{result.error()};
    return std::move(*result);
}

inline void need(Status result) {
    if (!result) throw Failure{result.error()};
}

template<class Function>
auto guarded(Function&& function) -> Result<std::invoke_result_t<Function>> {
    try {
        if constexpr (std::is_void_v<std::invoke_result_t<Function>>) {
            function();
            return {};
        } else {
            return function();
        }
    } catch (Failure& failure) {
        return std::move(failure.error);
    } catch (const std::bad_alloc&) {
        return Error{"error.formats.memory", {}};
    } catch (const std::exception& error) {
        return Error{"error.formats.unexpected", error.what()};
    } catch (...) {
        return Error{"error.formats.unexpected", {}};
    }
}

inline std::uint16_t load16(const std::uint8_t* data) {
    return static_cast<std::uint16_t>(data[0] | data[1] << 8);
}

inline std::uint32_t load32(const std::uint8_t* data) {
    return data[0] | static_cast<std::uint32_t>(data[1]) << 8 | static_cast<std::uint32_t>(data[2]) << 16
        | static_cast<std::uint32_t>(data[3]) << 24;
}

inline std::uint64_t load64(const std::uint8_t* data) {
    return load32(data) | static_cast<std::uint64_t>(load32(data + 4)) << 32;
}

template<class Integer>
void append(Bytes& bytes, Integer value) {
    for (std::size_t index = 0; index < sizeof(Integer); ++index) {
        bytes.push_back(static_cast<std::uint8_t>(static_cast<std::uint64_t>(value) >> (8 * index)));
    }
}

inline void appendUtf8(std::string& text, char32_t code) {
    if (code < 0x80) {
        text += static_cast<char>(code);
    } else if (code < 0x800) {
        text += static_cast<char>(0xC0 | code >> 6);
        text += static_cast<char>(0x80 | (code & 0x3F));
    } else if (code < 0x10000) {
        text += static_cast<char>(0xE0 | code >> 12);
        text += static_cast<char>(0x80 | (code >> 6 & 0x3F));
        text += static_cast<char>(0x80 | (code & 0x3F));
    } else {
        text += static_cast<char>(0xF0 | code >> 18);
        text += static_cast<char>(0x80 | (code >> 12 & 0x3F));
        text += static_cast<char>(0x80 | (code >> 6 & 0x3F));
        text += static_cast<char>(0x80 | (code & 0x3F));
    }
}

struct Utf8Char {
    char32_t code;
    unsigned length;
    bool valid;
};

inline Utf8Char readUtf8(std::string_view text, std::size_t offset) {
    const auto byte = [&](std::size_t index) { return static_cast<unsigned char>(text[offset + index]); };
    const unsigned first = byte(0);
    if (first < 0x80) return {first, 1, true};
    unsigned count = 0;
    unsigned low = 0x80;
    unsigned high = 0xBF;
    char32_t code = 0;
    if (first >= 0xC2 && first <= 0xDF) {
        count = 1;
        code = first & 0x1F;
    } else if (first >= 0xE0 && first <= 0xEF) {
        count = 2;
        code = first & 0x0F;
        if (first == 0xE0) low = 0xA0;
        if (first == 0xED) high = 0x9F;
    } else if (first >= 0xF0 && first <= 0xF4) {
        count = 3;
        code = first & 0x07;
        if (first == 0xF0) low = 0x90;
        if (first == 0xF4) high = 0x8F;
    } else {
        return {0xFFFD, 1, false};
    }
    for (unsigned index = 1; index <= count; ++index) {
        if (offset + index >= text.size() || byte(index) < low || byte(index) > high) return {0xFFFD, index, false};
        code = code << 6 | (byte(index) & 0x3F);
        low = 0x80;
        high = 0xBF;
    }
    return {code, count + 1, true};
}

inline bool isSpace(char letter) {
    return letter == ' ' || letter == '\t' || letter == '\n' || letter == '\r' || letter == '\f';
}

inline bool isAlpha(char letter) {
    return (letter >= 'a' && letter <= 'z') || (letter >= 'A' && letter <= 'Z');
}

inline bool isDigit(char letter) {
    return letter >= '0' && letter <= '9';
}

inline bool isAlnum(char letter) {
    return isAlpha(letter) || isDigit(letter);
}

inline char lower(char letter) {
    return letter >= 'A' && letter <= 'Z' ? static_cast<char>(letter + 32) : letter;
}

inline bool startsWithNoCase(std::string_view text, std::string_view lowerPrefix) {
    if (text.size() < lowerPrefix.size()) return false;
    for (std::size_t index = 0; index < lowerPrefix.size(); ++index) {
        if (lower(text[index]) != lowerPrefix[index]) return false;
    }
    return true;
}

}
