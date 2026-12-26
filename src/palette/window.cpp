#include "window.h"

#include <commctrl.h>
#include <dwmapi.h>
#include <shellscalingapi.h>

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace mt::palette {

Screen screenAt(POINT point) {
    const auto monitor = MonitorFromPoint(point, MONITOR_DEFAULTTONEAREST);
    MONITORINFO info{sizeof(MONITORINFO), {}, {}, 0};
    GetMonitorInfoW(monitor, &info);
    UINT x = 96, y = 96;
    GetDpiForMonitor(monitor, MDT_EFFECTIVE_DPI, &x, &y);
    return {info.rcWork, static_cast<float>(x) / 96};
}

bool animationsEnabled(const Theme& theme) {
    BOOL enabled = TRUE;
    SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &enabled, 0);
    return theme.animations && enabled;
}

bool forceForeground(HWND window) {
    if (SetForegroundWindow(window) && GetForegroundWindow() == window) return true;
    INPUT wake{};
    wake.type = INPUT_MOUSE;
    SendInput(1, &wake, sizeof(wake));
    if (SetForegroundWindow(window) && GetForegroundWindow() == window) return true;
    const HWND current = GetForegroundWindow();
    const DWORD thread = current ? GetWindowThreadProcessId(current, nullptr) : 0;
    DWORD_PTR ignored = 0;
    if (thread && thread != GetCurrentThreadId() &&
        SendMessageTimeoutW(current, WM_NULL, 0, 0, SMTO_ABORTIFHUNG | SMTO_BLOCK, 20, &ignored) &&
        AttachThreadInput(GetCurrentThreadId(), thread, TRUE)) {
        SetForegroundWindow(window);
        AttachThreadInput(GetCurrentThreadId(), thread, FALSE);
    }
    return GetForegroundWindow() == window;
}

float ease(float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    float low = 0, high = 1;
    for (int i = 0; i < 16; ++i) {
        const float s = (low + high) / 2;
        const float x = 3 * (1 - s) * (1 - s) * s * 0.2f + s * s * s;
        (x < t ? low : high) = s;
    }
    const float s = (low + high) / 2;
    return 3 * (1 - s) * s * s + s * s * s;
}

RectF toDips(const RECT& rect, float scale) {
    return {static_cast<float>(rect.left) / scale, static_cast<float>(rect.top) / scale,
        static_cast<float>(rect.right) / scale, static_cast<float>(rect.bottom) / scale};
}

HFONT createFont(std::wstring_view family, float size, float scale) {
    return CreateFontW(-static_cast<int>(std::lround(size * scale)), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH,
        std::wstring(family).c_str());
}

std::wstring windowText(HWND window) {
    std::wstring text(static_cast<std::size_t>(GetWindowTextLengthW(window)) + 1, L'\0');
    text.resize(static_cast<std::size_t>(GetWindowTextW(window, text.data(), static_cast<int>(text.size()))));
    return text;
}

namespace {

LRESULT CALLBACK editProcedure(HWND edit, UINT message, WPARAM wParam, LPARAM lParam, UINT_PTR, DWORD_PTR data) {
    auto& hooks = *reinterpret_cast<EditHooks*>(data);
    if ((message == WM_KEYDOWN || message == WM_CHAR) && hooks.key && hooks.key(message, wParam)) return 0;
    if (message == WM_NCDESTROY) RemoveWindowSubclass(edit, editProcedure, 1);
    const auto result = DefSubclassProc(edit, message, wParam, lParam);
    if (hooks.event && (message == WM_MOUSEMOVE || message == WM_MOUSELEAVE || message == WM_SETFOCUS || message == WM_KILLFOCUS)) {
        hooks.event(message);
    }
    if (message == WM_PAINT && !hooks.cue.empty() && GetWindowTextLengthW(edit) == 0) {
        const auto dc = GetDC(edit);
        const auto font = SelectObject(dc, reinterpret_cast<HFONT>(SendMessageW(edit, WM_GETFONT, 0, 0)));
        RECT rect{};
        SendMessageW(edit, EM_GETRECT, 0, reinterpret_cast<LPARAM>(&rect));
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, gdiColor(hooks.cueColor));
        HideCaret(edit);
        DrawTextW(dc, hooks.cue.c_str(), -1, &rect, DT_LEFT | DT_TOP | DT_NOPREFIX | DT_END_ELLIPSIS);
        ShowCaret(edit);
        SelectObject(dc, font);
        ReleaseDC(edit, dc);
    }
    return result;
}

}

void hookEdit(HWND edit, EditHooks* hooks) {
    SetWindowSubclass(edit, editProcedure, 1, reinterpret_cast<DWORD_PTR>(hooks));
}

Window::~Window() { destroy(); }

void Window::create(DWORD exStyle, DWORD style, const wchar_t* className) {
    WNDCLASSEXW type{};
    type.cbSize = sizeof(type);
    type.lpfnWndProc = procedure;
    type.hInstance = GetModuleHandleW(nullptr);
    type.lpszClassName = className;
    type.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    if (!RegisterClassExW(&type) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) throw std::runtime_error("RegisterClassEx");
    CreateWindowExW(exStyle, className, L"MultiTool", style, 0, 0, 0, 0, nullptr, nullptr, type.hInstance, this);
    if (!window_) throw std::runtime_error("CreateWindowEx");
}

void Window::destroy() {
    if (!window_) return;
    SetWindowLongPtrW(window_, GWLP_USERDATA, 0);
    DestroyWindow(window_);
    window_ = nullptr;
}

void Window::updateLayered(const Canvas& canvas, POINT origin, float opacity) {
    auto size = canvas.size();
    POINT source{};
    BLENDFUNCTION blend{AC_SRC_OVER, 0, static_cast<BYTE>(std::lround(std::clamp(opacity, 0.0f, 1.0f) * 255)), AC_SRC_ALPHA};
    if (!UpdateLayeredWindow(window_, nullptr, &origin, &size, canvas.dc(), &source, 0, &blend, ULW_ALPHA)) {
        throw std::runtime_error("UpdateLayeredWindow");
    }
}

void Window::decorate(const Theme& theme) {
    const DWM_WINDOW_CORNER_PREFERENCE corner = theme.radius == 0 ? DWMWCP_DONOTROUND : DWMWCP_ROUND;
    const COLORREF border = gdiColor(theme.border);
    DwmSetWindowAttribute(window_, DWMWA_WINDOW_CORNER_PREFERENCE, &corner, sizeof(corner));
    DwmSetWindowAttribute(window_, DWMWA_BORDER_COLOR, &border, sizeof(border));
}

LRESULT Window::message(UINT message, WPARAM wParam, LPARAM lParam) {
    return DefWindowProcW(window_, message, wParam, lParam);
}

LRESULT CALLBACK Window::procedure(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    if (message == WM_NCCREATE) {
        auto* self = static_cast<Window*>(reinterpret_cast<CREATESTRUCTW*>(lParam)->lpCreateParams);
        self->window_ = window;
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    auto* self = reinterpret_cast<Window*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (!self) return DefWindowProcW(window, message, wParam, lParam);
    try {
        return self->message(message, wParam, lParam);
    } catch (const std::exception&) {
        PostQuitMessage(1);
        return 0;
    }
}

}
