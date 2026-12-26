#include "overlay.h"

#include <windowsx.h>

namespace mt::screenapp {
namespace {

std::wstring clipboardText(HWND owner) {
    std::wstring text;
    if (!OpenClipboard(owner)) return text;
    if (const auto data = GetClipboardData(CF_UNICODETEXT)) {
        if (const auto* source = static_cast<const wchar_t*>(GlobalLock(data))) {
            text.assign(source, wcsnlen(source, GlobalSize(data) / sizeof(wchar_t)));
            GlobalUnlock(data);
        }
    }
    CloseClipboard();
    return text;
}

LPCWSTR shape(screen::Pointer pointer) {
    switch (pointer) {
    case screen::Pointer::Cross: return IDC_CROSS;
    case screen::Pointer::Move: return IDC_SIZEALL;
    case screen::Pointer::Hand: return IDC_HAND;
    case screen::Pointer::Text: return IDC_IBEAM;
    case screen::Pointer::Horizontal: return IDC_SIZEWE;
    case screen::Pointer::Vertical: return IDC_SIZENS;
    case screen::Pointer::Falling: return IDC_SIZENWSE;
    case screen::Pointer::Rising: return IDC_SIZENESW;
    default: return IDC_ARROW;
    }
}

}

Overlay::Overlay(screen::View& view, RECT desktop) : view_(view) { open(0, desktop, false); }

screen::Outcome Overlay::run() {
    view_.resume();
    if (!shown_) paintNow();
    ShowWindow(handle(), SW_SHOW);
    palette::forceForeground(handle());
    SetFocus(handle());
    shown_ = true;
    refresh();
    MSG message{};
    while (view_.outcome() == screen::Outcome::None) {
        if (GetMessageW(&message, nullptr, 0, 0) <= 0) return screen::Outcome::Cancel;
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    if (GetCapture() == handle()) ReleaseCapture();
    return view_.outcome();
}

LRESULT Overlay::message(UINT message, WPARAM wParam, LPARAM lParam) {
    const POINT point{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
    const bool shift = GetKeyState(VK_SHIFT) < 0, control = GetKeyState(VK_CONTROL) < 0;
    if (view_.outcome() != screen::Outcome::None) return Surface::message(message, wParam, lParam);
    switch (message) {
    case WM_LBUTTONDBLCLK:
        if (view_.doubleClick(point)) break;
        [[fallthrough]];
    case WM_LBUTTONDOWN:
        SetCapture(handle());
        view_.down(point, shift);
        break;
    case WM_MOUSEMOVE: view_.motion(point, shift); break;
    case WM_LBUTTONUP:
        view_.up(point, shift);
        if (GetCapture() == handle()) ReleaseCapture();
        break;
    case WM_CAPTURECHANGED: view_.targetLost(); break;
    case WM_RBUTTONUP: view_.key(VK_ESCAPE, false, false); break;
    case WM_MOUSEWHEEL:
        wheel_ += GET_WHEEL_DELTA_WPARAM(wParam);
        if (const int steps = wheel_ / WHEEL_DELTA) {
            wheel_ -= steps * WHEEL_DELTA;
            view_.wheel(steps);
        }
        break;
    case WM_KEYDOWN:
        if (control && wParam == 'V' && view_.typing()) view_.paste(clipboardText(handle()));
        else view_.key(static_cast<int>(wParam), shift, control);
        break;
    case WM_CHAR: view_.character(static_cast<wchar_t>(wParam)); break;
    case WM_SETCURSOR:
        SetCursor(LoadCursorW(nullptr, shape(view_.pointer())));
        return TRUE;
    case WM_ACTIVATE:
        if (LOWORD(wParam) == WA_INACTIVE && shown_ && !view_.editing()) view_.cancel();
        break;
    case WM_DISPLAYCHANGE:
    case WM_CLOSE: view_.cancel(); break;
    default: return Surface::message(message, wParam, lParam);
    }
    refresh();
    if (view_.outcome() != screen::Outcome::None) PostMessageW(handle(), WM_NULL, 0, 0);
    return 0;
}

}
