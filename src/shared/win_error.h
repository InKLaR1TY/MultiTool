#pragma once

#include <windows.h>

#include <string>
#include <string_view>

namespace mt {

inline void reportWinError(std::string* error, std::string_view operation, DWORD code = GetLastError()) {
    if (error) *error = std::string(operation) + " (" + std::to_string(code) + ")";
}

}
