#pragma once

#include "image.h"

namespace mt::screen {

RECT desktopArea();
Image capture(RECT area, bool withCursor = false);

struct Target {
    HWND window = nullptr;
    RECT area{};
    bool operator==(const Target&) const = default;
};

std::vector<Target> visibleWindows(RECT desktop);
const Target* targetAt(const std::vector<Target>& targets, POINT point);
RECT monitorArea(POINT point);
float monitorScale(POINT point);
bool blank(const Image& image);

}
