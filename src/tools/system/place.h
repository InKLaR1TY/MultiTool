#pragma once

#include <windows.h>

#include <vector>

namespace mt::system {

struct Cells {
    int columns = 1, rows = 1, column = 0, row = 0, columnSpan = 1, rowSpan = 1;

    bool valid() const;
};

struct Display {
    HMONITOR handle = nullptr;
    RECT area{}, work{};
    UINT dpi = 96;
    bool primary = false;
};

RECT zone(const RECT& work, const Cells& cells, int gap);
RECT moved(const RECT& window, const RECT& from, const RECT& to, double scale);
RECT centred(const RECT& zone, SIZE size);
std::size_t nextDisplay(std::size_t count, std::size_t current);
std::vector<Display> displays();
std::size_t displayOf(const std::vector<Display>& all, HWND window);

}
