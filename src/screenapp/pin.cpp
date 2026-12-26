#include "pin.h"

#include <windowsx.h>

#include <algorithm>
#include <cmath>

namespace mt::screenapp {

Pin::Pin(const Theme& theme, screen::Image image, POINT place, std::function<void(HWND, const screen::Image&)> save)
    : theme_(theme), image_(std::move(image)), save_(std::move(save)) {
    open(WS_EX_LAYERED, {place.x, place.y, place.x + image_.width, place.y + image_.height}, false);
    SetWindowTextW(handle(), label("screen.pin.title").c_str());
    SetLayeredWindowAttributes(handle(), 0, 255, LWA_ALPHA);
}

void Pin::run() {
    paintNow();
    ShowWindow(handle(), SW_SHOW);
    palette::forceForeground(handle());
    MSG message{};
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
}

void Pin::draw(screen::Painter& painter) {
    if (!bitmap_) bitmap_ = painter.bitmap(image_);
    const auto size = painter.target()->GetSize();
    if (bitmap_) painter.target()->DrawBitmap(bitmap_.Get(), D2D1::RectF(0, 0, size.width, size.height), 1,
        scale_ >= 3 ? D2D1_BITMAP_INTERPOLATION_MODE_NEAREST_NEIGHBOR : D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
    painter.frame({0, 0, size.width, size.height}, GetForegroundWindow() == handle() ? theme_.accentFill : theme_.borderControl, 1);
}

void Pin::zoom(int steps, POINT around) {
    const float smallest = std::min(1.f, 24.f / static_cast<float>(std::min(image_.width, image_.height)));
    const float largest = std::max(1.f, std::min(8.f, 12000.f / static_cast<float>(std::max(image_.width, image_.height))));
    const float next = steps ? std::clamp(scale_ * std::pow(1.1f, static_cast<float>(steps)), smallest, largest) : 1;
    RECT area{};
    GetWindowRect(handle(), &area);
    const float ratio = next / scale_;
    scale_ = std::abs(next - 1) < 0.04f ? 1 : next;
    const int width = std::max(1, static_cast<int>(std::lround(image_.width * scale_))), height = std::max(1, static_cast<int>(std::lround(image_.height * scale_)));
    SetWindowPos(handle(), nullptr, around.x - std::lround((around.x - area.left) * ratio), around.y - std::lround((around.y - area.top) * ratio),
        width, height, SWP_NOZORDER | SWP_NOACTIVATE);
    refresh();
}

void Pin::fade(int steps) {
    opacity_ = std::clamp(opacity_ + steps * 20, 55, 255);
    SetLayeredWindowAttributes(handle(), 0, static_cast<BYTE>(opacity_), LWA_ALPHA);
}

void Pin::menu(POINT point) {
    const auto list = CreatePopupMenu();
    AppendMenuW(list, MF_STRING, 1, (label("screen.do.copy") + L"\tCtrl+C").c_str());
    AppendMenuW(list, MF_STRING, 2, (label("screen.do.save") + L"\tCtrl+S").c_str());
    AppendMenuW(list, MF_STRING, 3, (label("screen.pin.reset") + L"\t1").c_str());
    AppendMenuW(list, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(list, MF_STRING, 4, (label("screen.do.close") + L"\tEsc").c_str());
    const auto chosen = TrackPopupMenu(list, TPM_RETURNCMD | TPM_RIGHTBUTTON, point.x, point.y, 0, handle(), nullptr);
    DestroyMenu(list);
    constexpr int keys[]{0, 'C', 'S', '1', VK_ESCAPE};
    if (chosen > 0 && chosen < 5) SendMessageW(handle(), WM_APP, static_cast<WPARAM>(keys[chosen]), 0);
}

LRESULT Pin::message(UINT message, WPARAM wParam, LPARAM lParam) {
    const bool control = GetKeyState(VK_CONTROL) < 0;
    switch (message) {
    case WM_LBUTTONDOWN:
        ReleaseCapture();
        SendMessageW(handle(), WM_NCLBUTTONDOWN, HTCAPTION, 0);
        return 0;
    case WM_NCLBUTTONDBLCLK:
    case WM_LBUTTONDBLCLK:
    case WM_CLOSE: close(); return 0;
    case WM_RBUTTONUP: {
        POINT point{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
        ClientToScreen(handle(), &point);
        menu(point);
        return 0;
    }
    case WM_MOUSEWHEEL: {
        wheel_ += GET_WHEEL_DELTA_WPARAM(wParam);
        const int steps = wheel_ / WHEEL_DELTA;
        wheel_ -= steps * WHEEL_DELTA;
        if (control && steps) fade(steps);
        else if (control) return 0;
        else if (steps) zoom(steps, {GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)});
        return 0;
    }
    case WM_KEYDOWN: {
        const int dx = wParam == VK_LEFT ? -1 : wParam == VK_RIGHT ? 1 : 0, dy = wParam == VK_UP ? -1 : wParam == VK_DOWN ? 1 : 0;
        if (dx || dy) {
            RECT area{};
            GetWindowRect(handle(), &area);
            SetWindowPos(handle(), nullptr, area.left + dx, area.top + dy, 0, 0, SWP_NOSIZE | SWP_NOZORDER);
            return 0;
        }
        if ((wParam == 'C' || wParam == 'S') && !control) return 0;
        [[fallthrough]];
    }
    case WM_APP:
        if (wParam == VK_ESCAPE) close();
        else if (wParam == 'C') screen::copyToClipboard(handle(), image_);
        else if (wParam == 'S') save_(handle(), image_);
        else if (wParam == '1') {
            RECT area{};
            GetWindowRect(handle(), &area);
            zoom(0, {area.left, area.top});
        }
        return 0;
    case WM_ACTIVATE: refresh(); return 0;
    default: return Surface::message(message, wParam, lParam);
    }
}

}
