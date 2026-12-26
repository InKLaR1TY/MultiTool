#include "capture.h"

#include <dwmapi.h>
#include <shellscalingapi.h>

#include <algorithm>

namespace mt::screen {
namespace {

void drawCursor(HDC dc, RECT area) {
    CURSORINFO cursor{sizeof(cursor)};
    ICONINFO icon{};
    if (!GetCursorInfo(&cursor) || !(cursor.flags & CURSOR_SHOWING) || !GetIconInfo(cursor.hCursor, &icon)) return;
    DrawIconEx(dc, cursor.ptScreenPos.x - static_cast<int>(icon.xHotspot) - area.left,
        cursor.ptScreenPos.y - static_cast<int>(icon.yHotspot) - area.top, cursor.hCursor, 0, 0, 0, nullptr, DI_NORMAL);
    if (icon.hbmColor) DeleteObject(icon.hbmColor);
    if (icon.hbmMask) DeleteObject(icon.hbmMask);
}

struct Search {
    RECT desktop;
    std::vector<Target> found;
};

RECT frame(HWND window) {
    RECT area{};
    if (FAILED(DwmGetWindowAttribute(window, DWMWA_EXTENDED_FRAME_BOUNDS, &area, sizeof(area)))) GetWindowRect(window, &area);
    return area;
}

void addTarget(Search& search, HWND window, RECT area) {
    RECT seen{};
    if (IntersectRect(&seen, &area, &search.desktop) && seen.right - seen.left >= 8 && seen.bottom - seen.top >= 8)
        search.found.push_back({window, seen});
}

BOOL CALLBACK addChild(HWND window, LPARAM data) {
    auto& search = *reinterpret_cast<Search*>(data);
    if (search.found.size() > 2000) return FALSE;
    RECT area{};
    if (IsWindowVisible(window) && GetWindowRect(window, &area) && area.right - area.left >= 80 && area.bottom - area.top >= 60)
        addTarget(search, window, area);
    return TRUE;
}

BOOL CALLBACK addWindow(HWND window, LPARAM data) {
    auto& search = *reinterpret_cast<Search*>(data);
    if (!IsWindowVisible(window) || IsIconic(window)) return TRUE;
    DWORD cloaked = 0;
    if (SUCCEEDED(DwmGetWindowAttribute(window, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked) return TRUE;
    const auto style = GetWindowLongPtrW(window, GWL_EXSTYLE);
    if ((style & WS_EX_TRANSPARENT) && (style & WS_EX_LAYERED)) return TRUE;
    Search children{search.desktop, {}};
    EnumChildWindows(window, addChild, reinterpret_cast<LPARAM>(&children));
    const RECT whole = frame(window);
    std::ranges::stable_sort(children.found, [](const Target& a, const Target& b) {
        return std::int64_t(a.area.right - a.area.left) * (a.area.bottom - a.area.top) <
            std::int64_t(b.area.right - b.area.left) * (b.area.bottom - b.area.top);
    });
    for (auto& child : children.found) {
        RECT inside{};
        if (IntersectRect(&inside, &child.area, &whole)) search.found.push_back({child.window, inside});
    }
    addTarget(search, window, whole);
    return search.found.size() < 6000;
}

}

RECT desktopArea() {
    const int left = GetSystemMetrics(SM_XVIRTUALSCREEN), top = GetSystemMetrics(SM_YVIRTUALSCREEN);
    return {left, top, left + GetSystemMetrics(SM_CXVIRTUALSCREEN), top + GetSystemMetrics(SM_CYVIRTUALSCREEN)};
}

Image capture(RECT area, bool withCursor) {
    const int width = area.right - area.left, height = area.bottom - area.top;
    if (width <= 0 || height <= 0) return {};
    const HDC screen = GetDC(nullptr);
    if (!screen) return {};
    const HDC memory = CreateCompatibleDC(screen);
    BITMAPINFO info{};
    info.bmiHeader = {sizeof(BITMAPINFOHEADER), width, -height, 1, 32, BI_RGB};
    void* bits = nullptr;
    const HBITMAP bitmap = memory ? CreateDIBSection(screen, &info, DIB_RGB_COLORS, &bits, nullptr, 0) : nullptr;
    Image image;
    if (bitmap) {
        const auto old = SelectObject(memory, bitmap);
        const bool copied = BitBlt(memory, 0, 0, width, height, screen, area.left, area.top, SRCCOPY | CAPTUREBLT) != FALSE;
        if (copied && withCursor) drawCursor(memory, area);
        GdiFlush();
        if (copied) {
            image = Image(width, height);
            const auto* source = static_cast<const std::uint32_t*>(bits);
            std::transform(source, source + image.pixels.size(), image.pixels.begin(), [](std::uint32_t color) { return color | 0xFF000000u; });
        }
        SelectObject(memory, old);
        DeleteObject(bitmap);
    }
    if (memory) DeleteDC(memory);
    ReleaseDC(nullptr, screen);
    return image;
}

std::vector<Target> visibleWindows(RECT desktop) {
    Search search{desktop, {}};
    EnumWindows(addWindow, reinterpret_cast<LPARAM>(&search));
    return search.found;
}

const Target* targetAt(const std::vector<Target>& targets, POINT point) {
    const auto found = std::ranges::find_if(targets, [&](const Target& target) { return PtInRect(&target.area, point) != FALSE; });
    return found == targets.end() ? nullptr : &*found;
}

RECT monitorArea(POINT point) {
    MONITORINFO info{sizeof(info)};
    GetMonitorInfoW(MonitorFromPoint(point, MONITOR_DEFAULTTONEAREST), &info);
    return info.rcMonitor;
}

float monitorScale(POINT point) {
    UINT x = 96, y = 96;
    GetDpiForMonitor(MonitorFromPoint(point, MONITOR_DEFAULTTONEAREST), MDT_EFFECTIVE_DPI, &x, &y);
    return static_cast<float>(x) / 96;
}

bool blank(const Image& image) {
    return image.empty() || std::ranges::all_of(image.pixels, [first = image.pixels.front()](std::uint32_t color) { return color == first; });
}

}
