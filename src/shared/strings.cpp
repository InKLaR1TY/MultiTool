#include "strings.h"

#include <windows.h>

#include <limits>

namespace mt {

std::optional<std::wstring> utf8ToWide(std::string_view text) {
    if (text.empty()) return std::wstring{};
    if (text.size() > std::numeric_limits<int>::max()) return std::nullopt;
    const int size = static_cast<int>(text.size());
    const int count = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), size, nullptr, 0);
    if (!count) return std::nullopt;
    std::wstring result(static_cast<std::size_t>(count), L'\0');
    if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), size, result.data(), count)) {
        return std::nullopt;
    }
    return result;
}

std::optional<std::string> wideToUtf8(std::wstring_view text) {
    if (text.empty()) return std::string{};
    if (text.size() > std::numeric_limits<int>::max()) return std::nullopt;
    const int size = static_cast<int>(text.size());
    const int count = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(), size, nullptr, 0, nullptr, nullptr);
    if (!count) return std::nullopt;
    std::string result(static_cast<std::size_t>(count), '\0');
    if (!WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(), size, result.data(), count, nullptr, nullptr)) {
        return std::nullopt;
    }
    return result;
}

std::string asciiLower(std::string_view text) {
    std::string result(text);
    for (char& letter : result) {
        if (letter >= 'A' && letter <= 'Z') letter = static_cast<char>(letter + ('a' - 'A'));
    }
    return result;
}

bool equalsIgnoreCase(std::wstring_view left, std::wstring_view right) {
    if (left.size() != right.size() || left.size() > std::numeric_limits<int>::max()) return false;
    if (left.empty()) return true;
    const int size = static_cast<int>(left.size());
    return CompareStringOrdinal(left.data(), size, right.data(), size, TRUE) == CSTR_EQUAL;
}

}
