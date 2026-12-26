#pragma once

#include <cstdint>

namespace mt::formats::detail {

inline constexpr std::uint32_t zipLocalSignature = 0x04034B50;
inline constexpr std::uint32_t zipCentralSignature = 0x02014B50;
inline constexpr std::uint32_t zipEndSignature = 0x06054B50;
inline constexpr std::uint32_t zipWideEndSignature = 0x06064B50;
inline constexpr std::uint32_t zipWideLocatorSignature = 0x07064B50;
inline constexpr std::uint32_t zipWideMark = 0xFFFFFFFF;
inline constexpr std::uint16_t zipWideExtra = 0x0001;
inline constexpr std::uint16_t zipNtfsExtra = 0x000A;
inline constexpr std::uint16_t zipTimeExtra = 0x5455;
inline constexpr std::uint16_t zipUnicodeNameExtra = 0x7075;
inline constexpr std::uint16_t zipPaddingExtra = 0xA220;
inline constexpr std::uint16_t zipUtf8Flag = 1u << 11;

std::uint32_t dosTimeFromUnix(std::int64_t unixSeconds);

}
