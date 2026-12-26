#pragma once

#include "ui/state.h"

#include <filesystem>

namespace mt::palette {

struct Options {
    MenuStyle style = MenuStyle::Radial;
    bool hold = false, prewarm = false, tray = false, measure = false, ask = false;
    std::optional<POINT> point;
    HWND window = nullptr;
    std::string action;
    std::filesystem::path files, renderTest;
};

MenuStyle parseStyle(std::string_view name);
std::optional<Options> parseOptions(const std::vector<std::wstring>& arguments);
std::optional<std::vector<std::wstring>> takeFiles(const std::filesystem::path& path);

}
