#include "place.h"

#include <shellscalingapi.h>

#include <algorithm>
#include <cmath>
#include <tuple>

namespace mt::system {
namespace {

int along(int start, int length, int size, double ratio) {
    return start + static_cast<int>(std::lround(std::max(0, length - size) * std::clamp(ratio, 0.0, 1.0)));
}

double place(int start, int length, int position, int size) {
    return length > size ? static_cast<double>(position - start) / (length - size) : 0;
}

}

bool Cells::valid() const {
    const auto fits = [](int count, int first, int span) { return count >= 1 && count <= 24 && first >= 0 && span >= 1 && first < count && span <= count - first; };
    return fits(columns, column, columnSpan) && fits(rows, row, rowSpan);
}

RECT zone(const RECT& work, const Cells& cells, int gap) {
    const auto edges = [gap](LONG start, LONG end, int count, int first, int span) {
        const double step = static_cast<double>(end - start - gap) / count;
        return std::pair{start + gap + std::lround(first * step), start + std::lround((first + span) * step)};
    };
    const auto [left, right] = edges(work.left, work.right, cells.columns, cells.column, cells.columnSpan);
    const auto [top, bottom] = edges(work.top, work.bottom, cells.rows, cells.row, cells.rowSpan);
    return {left, top, right, bottom};
}

RECT moved(const RECT& window, const RECT& from, const RECT& to, double scale) {
    const int fromWidth = from.right - from.left, fromHeight = from.bottom - from.top;
    const int toWidth = to.right - to.left, toHeight = to.bottom - to.top;
    const int width = window.right - window.left, height = window.bottom - window.top;
    const int newWidth = width >= fromWidth ? toWidth : std::min(toWidth, static_cast<int>(std::lround(width * scale)));
    const int newHeight = height >= fromHeight ? toHeight : std::min(toHeight, static_cast<int>(std::lround(height * scale)));
    const int left = along(to.left, toWidth, newWidth, place(from.left, fromWidth, window.left, width));
    const int top = along(to.top, toHeight, newHeight, place(from.top, fromHeight, window.top, height));
    return {left, top, left + newWidth, top + newHeight};
}

RECT centred(const RECT& zone, SIZE size) {
    const LONG left = zone.left + std::max(0L, (zone.right - zone.left - size.cx) / 2), top = zone.top + std::max(0L, (zone.bottom - zone.top - size.cy) / 2);
    return {left, top, left + size.cx, top + size.cy};
}

std::size_t nextDisplay(std::size_t count, std::size_t current) { return count ? (current + 1) % count : 0; }

std::vector<Display> displays() {
    std::vector<Display> all;
    EnumDisplayMonitors(nullptr, nullptr, [](HMONITOR handle, HDC, LPRECT, LPARAM target) -> BOOL {
        MONITORINFO info{sizeof(info)};
        if (!GetMonitorInfoW(handle, &info)) return TRUE;
        Display display{handle, info.rcMonitor, info.rcWork, 96, (info.dwFlags & MONITORINFOF_PRIMARY) != 0};
        UINT vertical = 0;
        if (FAILED(GetDpiForMonitor(handle, MDT_EFFECTIVE_DPI, &display.dpi, &vertical))) display.dpi = 96;
        reinterpret_cast<std::vector<Display>*>(target)->push_back(display);
        return TRUE;
    }, reinterpret_cast<LPARAM>(&all));
    std::ranges::sort(all, {}, [](const Display& display) { return std::tuple(display.area.left, display.area.top); });
    return all;
}

std::size_t displayOf(const std::vector<Display>& all, HWND window) {
    const auto found = std::ranges::find(all, MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST), &Display::handle);
    return found == all.end() ? 0 : static_cast<std::size_t>(found - all.begin());
}

}
