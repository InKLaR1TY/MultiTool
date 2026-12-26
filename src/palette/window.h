#pragma once

#include "ui/render.h"

#include <functional>

namespace mt::palette {

struct Screen {
    RECT work{};
    float scale = 1;
};

Screen screenAt(POINT point);
bool animationsEnabled(const Theme& theme);
bool forceForeground(HWND window);
float ease(float progress);
RectF toDips(const RECT& rect, float scale);

class Window {
public:
    virtual ~Window();
    Window(const Window&) = delete;
    Window& operator=(const Window&) = delete;
    HWND handle() const { return window_; }

protected:
    Window() = default;
    void create(DWORD exStyle, DWORD style, const wchar_t* className);
    void destroy();
    void updateLayered(const Canvas& canvas, POINT origin, float opacity);
    void decorate(const Theme& theme);
    virtual LRESULT message(UINT message, WPARAM wParam, LPARAM lParam);

private:
    static LRESULT CALLBACK procedure(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
    HWND window_ = nullptr;
};

inline constexpr wchar_t paletteClass[] = L"MultiTool.Palette";
inline constexpr wchar_t viewClass[] = L"MultiTool.PaletteView";

class Brush {
public:
    explicit Brush(uint32_t color) : brush_(CreateSolidBrush(RGB(color >> 16, (color >> 8) & 255, color & 255))) {}
    ~Brush() { DeleteObject(brush_); }
    Brush(const Brush&) = delete;
    Brush& operator=(const Brush&) = delete;
    HBRUSH get() const { return brush_; }

private:
    HBRUSH brush_;
};

inline COLORREF gdiColor(uint32_t color) { return RGB(color >> 16, (color >> 8) & 255, color & 255); }
struct EditHooks {
    std::wstring cue;
    uint32_t cueColor = 0;
    std::function<bool(UINT message, WPARAM wParam)> key;
    std::function<void(UINT message)> event;
};

void hookEdit(HWND edit, EditHooks* hooks);
HFONT createFont(std::wstring_view family, float size, float scale);
std::wstring windowText(HWND window);

}
