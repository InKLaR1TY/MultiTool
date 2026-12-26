#pragma once

#include "shared/tool_launch.h"

#include <filesystem>
#include <optional>
#include <span>
#include <string_view>

namespace mt::tools {

enum class Mode { Window, Run, Alarm, Elevated };

struct Options {
    Mode mode = Mode::Window;
    const ToolInfo* tool = nullptr;
    std::filesystem::path job;
    std::wstring channel;
    HWND window = nullptr;
};

struct Task {
    std::vector<std::wstring> files;
    std::string text;
    Json params = Json::Object{};
};

std::optional<Options> readOptions(std::span<const std::wstring_view> args);
std::optional<Task> readTask(const Json& job);

}
