#pragma once

#include "json.h"
#include "win_handle.h"

#include <filesystem>
#include <string_view>

namespace mt::core {

struct PaletteRequest {
    std::string_view style;
    POINT point;
    HWND target = nullptr;
    bool prewarm = false;
    bool tray = false;
    std::string_view action{};
    std::filesystem::path files{};
};

WinHandle launchPalette(const PaletteRequest& request, std::string* error);
WinHandle launchStudio(std::string* error);
WinHandle launchWorker(const Json& job, std::string* error);
std::filesystem::path stageFiles(const Json& files, std::string* error);
void removeStagedFile(const std::filesystem::path& file);

}
