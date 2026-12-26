#include "bar.h"

#include "screen/capture.h"

#include <windowsx.h>

#include <algorithm>
#include <cmath>

namespace mt::screenapp {

Bar::Bar(const Theme& theme, RECT place, bool buttons, bool record) : theme_(theme), near_(place), buttons_(buttons), record_(record) {
    scale_ = screen::monitorScale({(place.left + place.right) / 2, (place.top + place.bottom) / 2});
    open(WS_EX_NOACTIVATE, {}, true);
}

D2D1_RECT_F Bar::button(int index) const {
    const float height = 44 * scale_, cell = 34 * scale_, pad = 5 * scale_;
    const float left = width_ - pad - cell * (2 - index);
    return {left, pad, left + cell, height - pad};
}

int Bar::at(LPARAM lParam) const {
    if (!buttons_) return -1;
    for (int i = 0; i < 2; ++i) {
        const auto area = button(i);
        if (GET_X_LPARAM(lParam) >= area.left && GET_X_LPARAM(lParam) < area.right) return i;
    }
    return -1;
}

void Bar::show(std::wstring text) {
    if (text == text_) return;
    text_ = std::move(text);
    const float need = painter_.measure(text_, 14 * scale_).width + (28 + (record_ ? 18 : 0) + (buttons_ ? 74 : 0)) * scale_;
    width_ = std::max(width_, std::ceil(need));
    const LONG width = static_cast<LONG>(width_), height = std::lround(44 * scale_), gap = std::lround(12 * scale_);
    const RECT screen = screen::monitorArea({(near_.left + near_.right) / 2, (near_.top + near_.bottom) / 2});
    LONG top = near_.bottom + gap;
    if (top + height > screen.bottom) top = near_.top - gap - height;
    if (top < screen.top) top = screen.bottom - height - gap * 5;
    const LONG left = std::clamp<LONG>((near_.left + near_.right - width) / 2, screen.left, std::max(screen.left, screen.right - width));
    SetWindowPos(handle(), HWND_TOPMOST, left, top, width, height, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    const auto round = static_cast<int>(10 * scale_);
    SetWindowRgn(handle(), CreateRoundRectRgn(0, 0, width + 1, height + 1, round * 2, round * 2), TRUE);
    paintNow();
}

void Bar::draw(screen::Painter& painter) {
    const float height = 44 * scale_;
    painter.fill({0, 0, width_, height}, theme_.surface);
    painter.frame({0, 0, width_, height}, theme_.border, 1, 10 * scale_);
    float x = 14 * scale_;
    if (record_) {
        painter.target()->FillEllipse({{x + 5 * scale_, height / 2}, 5 * scale_, 5 * scale_}, painter.brush(theme_.danger));
        x += 18 * scale_;
    }
    painter.text(text_, {x, 0, width_, height}, 14 * scale_, theme_.text);
    if (!buttons_) return;
    for (int i = 0; i < 2; ++i) {
        const auto area = button(i);
        if (hovered_ == i) painter.fill(area, theme_.surfaceHover, 1, 5 * scale_);
        const float size = 20 * scale_;
        painter.icon(i == 0 ? "ui.check" : "ui.close", {(area.left + area.right - size) / 2, (area.top + area.bottom - size) / 2}, size, theme_.text);
    }
}

LRESULT Bar::message(UINT message, WPARAM wParam, LPARAM lParam) {
    switch (message) {
    case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
    case WM_MOUSEMOVE: {
        TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, handle(), 0};
        TrackMouseEvent(&track);
        if (const int now = at(lParam); now != hovered_) {
            hovered_ = now;
            refresh();
        }
        return 0;
    }
    case WM_MOUSELEAVE:
        hovered_ = -1;
        refresh();
        return 0;
    case WM_LBUTTONUP:
        if (const int now = at(lParam); now >= 0) choice_ = now == 0 ? Choice::Stop : Choice::Cancel;
        return 0;
    case WM_CLOSE:
        choice_ = Choice::Stop;
        return 0;
    default: return Surface::message(message, wParam, lParam);
    }
}

Frame::Frame(const Theme& theme, RECT area) : color_(theme.accentFill) {
    const LONG edge = std::max(2L, std::lround(3 * screen::monitorScale({area.left, area.top})));
    const LONG width = area.right - area.left, height = area.bottom - area.top;
    InflateRect(&area, edge, edge);
    open(WS_EX_NOACTIVATE | WS_EX_TRANSPARENT | WS_EX_LAYERED, area, true);
    SetLayeredWindowAttributes(handle(), 0, 255, LWA_ALPHA);
    const auto ring = CreateRectRgn(0, 0, width + edge * 2, height + edge * 2);
    const auto hole = CreateRectRgn(edge, edge, width + edge, height + edge);
    CombineRgn(ring, ring, hole, RGN_DIFF);
    DeleteObject(hole);
    SetWindowRgn(handle(), ring, FALSE);
    ShowWindow(handle(), SW_SHOWNOACTIVATE);
    paintNow();
}

void Frame::draw(screen::Painter& painter) { painter.target()->Clear(D2D1::ColorF(color_)); }

}
