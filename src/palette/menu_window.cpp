#include "menu_window.h"

#include <cmath>

namespace mt::palette {

namespace {

constexpr UINT invokeMessage = WM_APP + 1;
constexpr float appearTime = 90, fadeTime = 60;
constexpr ULONGLONG lostRelease = 1000, idleHold = 15000;

}

UINT controlMessage() {
    static const UINT message = RegisterWindowMessageW(L"MultiTool.Palette.Control");
    return message;
}

ULONGLONG releaseTime(WPARAM message, ULONGLONG now) {
    const auto stamp = static_cast<std::uint32_t>(static_cast<std::uint64_t>(message) >> 32);
    const auto age = static_cast<std::uint32_t>(now) - stamp;
    return stamp && age < 10000 ? now - age : now;
}

bool HoldGuard::lost(bool ownerAlive, bool pressed, POINT pointer, ULONGLONG now) {
    if (!ownerAlive) return true;
    const bool moved = !pointer_ || pointer_->x != pointer.x || pointer_->y != pointer.y;
    pointer_ = pointer;
    if (pressed || (moved && !pressed_)) since_ = now;
    pressed_ = pressed_ || pressed;
    return now - since_ >= (pressed_ ? lostRelease : idleHold);
}

namespace {

bool ownWindow(HWND window) {
    DWORD process = 0;
    return window && GetWindowThreadProcessId(window, &process) && process == GetCurrentProcessId();
}

}

MenuWindow::MenuWindow(const MenuEvents& events, bool hold, DWORD style, bool visible)
    : events_(events), hold_(hold), visible_(visible) {
    const DWORD passive = (hold ? WS_EX_NOACTIVATE : 0UL) | (visible ? 0UL : WS_EX_TRANSPARENT | WS_EX_NOACTIVATE);
    create(WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_TOPMOST | passive, WS_POPUP | style, paletteClass);
}

void MenuWindow::attach(Canvas& canvas, const Model& model, const Theme& theme) {
    canvas_ = &canvas;
    model_ = &model;
    theme_ = theme;
    animate_ = animationsEnabled(theme);
}

void MenuWindow::reveal() {
    opened_ = true;
    openedAt_ = GetTickCount64();
    ShowWindow(handle(), SW_SHOWNOACTIVATE);
    if (events_.shown) events_.shown();
    beneath_ = events_.front();
    waiting_ = !hold_ && model_->contextPending && !ownWindow(beneath_);
    if (!hold_ && !waiting_) activate();
    SetTimer(handle(), frameTimer, USER_TIMER_MINIMUM, nullptr);
}

void MenuWindow::awaitContext() {
    const HWND front = events_.front();
    if (front && front != beneath_ && !ownWindow(front)) cancel();
    else if (!model_->contextPending || GetTickCount64() - openedAt_ >= contextWait) activate();
}

void MenuWindow::activate() {
    hold_ = waiting_ = false;
    if (!visible_) return;
    SetWindowLongPtrW(handle(), GWL_EXSTYLE, GetWindowLongPtrW(handle(), GWL_EXSTYLE) & ~static_cast<LONG_PTR>(WS_EX_NOACTIVATE));
    activated_ = forceForeground(handle());
    SetFocus(handle());
}

void MenuWindow::retire() {
    opened_ = false;
    KillTimer(handle(), frameTimer);
}

void MenuWindow::guard(HANDLE owner, int button) {
    owner_.reset(owner);
    button_ = button;
}

void MenuWindow::hide() {
    retire();
    ShowWindow(handle(), SW_HIDE);
}

void MenuWindow::cancel() {
    if (!opened_ || closingAt_) return;
    if (animate_) closingAt_ = GetTickCount64();
    else {
        hide();
        events_.closed();
    }
}

void MenuWindow::finish(const MenuNode& node) {
    if (!opened_ || closingAt_) return;
    retire();
    if (!activated_) ShowWindow(handle(), SW_HIDE);
    events_.run(node);
}

float MenuWindow::opacity(ULONGLONG now) const {
    if (!visible_) return 0;
    if (!animate_) return 1;
    if (closingAt_) return std::max(0.0f, 1 - static_cast<float>(now - closingAt_) / fadeTime);
    return ease(static_cast<float>(now - openedAt_) / appearTime);
}

bool MenuWindow::animating(ULONGLONG now) const {
    return animate_ && (closingAt_ || now - openedAt_ <= static_cast<ULONGLONG>(appearTime) + 20);
}

bool MenuWindow::closed(ULONGLONG now) {
    if (!closingAt_ || now - closingAt_ < static_cast<ULONGLONG>(fadeTime)) return false;
    hide();
    events_.closed();
    return true;
}

bool MenuWindow::clickedOutside() const {
    if (hold_ || GetForegroundWindow() == handle()) return false;
    if (GetAsyncKeyState(VK_LBUTTON) >= 0 && GetAsyncKeyState(VK_RBUTTON) >= 0) return false;
    POINT cursor{};
    GetCursorPos(&cursor);
    return WindowFromPoint(cursor) != handle();
}

LRESULT MenuWindow::message(UINT message, WPARAM wParam, LPARAM lParam) {
    if (message == controlMessage()) {
        events_.control(wParam, lParam);
        return 0;
    }
    switch (message) {
    case WM_TIMER:
        if (wParam == frameTimer && opened_) {
            if (visible_ && !closingAt_ && clickedOutside()) cancel();
            if (hold_ && !closingAt_ && button_) {
                POINT pointer{};
                GetCursorPos(&pointer);
                const bool alive = !owner_ || WaitForSingleObject(owner_.get(), 0) == WAIT_TIMEOUT;
                if (guard_.lost(alive, GetAsyncKeyState(button_) < 0, pointer, GetTickCount64())) cancel();
            }
            if (waiting_ && opened_ && !closingAt_) awaitContext();
            if (!opened_) return 0;
            tick();
        }
        return 0;
    case WM_ACTIVATE:
        if (LOWORD(wParam) == WA_INACTIVE && opened_ && activated_) cancel();
        return 0;
    case WM_MOUSEACTIVATE: return hold_ ? MA_NOACTIVATE : MA_ACTIVATE;
    case WM_CLOSE: cancel(); return 0;
    case WM_ERASEBKGND: return 1;
    case invokeMessage:
        if (lParam) collapse();
        else invoke(static_cast<int>(wParam));
        return 0;
    case WM_GETOBJECT:
        if (opened_ && !hold_ && static_cast<long>(lParam) == -25) {
            if (!accessibility_) accessibility_ = std::make_unique<Accessibility>(handle(), [this] { return accessible(); },
                [this](int index, bool close) { PostMessageW(handle(), invokeMessage, static_cast<WPARAM>(index), close); });
            return accessibility_->provide(wParam, lParam);
        }
        break;
    default: break;
    }
    return Window::message(message, wParam, lParam);
}

}
