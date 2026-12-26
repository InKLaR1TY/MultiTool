#pragma once

#include <windows.h>

#include <chrono>
#include <filesystem>
#include <functional>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

namespace mt {

struct ProcessResult {
    DWORD exitCode = 0;
    std::string error;
    bool cancelled = false;
};

enum class EnginePriority { Normal, Background };
enum class EngineSigns { Reading, AnyWork };

ProcessResult runEngine(const std::filesystem::path& executable, const std::vector<std::wstring>& arguments,
    std::stop_token stop, std::chrono::milliseconds stall, const std::function<void(std::string_view)>& onLine = {},
    EnginePriority priority = EnginePriority::Normal, const std::filesystem::path& directory = {}, std::size_t lineLimit = 8192,
    EngineSigns signs = EngineSigns::Reading);

}
