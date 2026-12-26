#include "ask_window.h"

#include "shared/strings.h"

#include <uxtheme.h>
#include <windowsx.h>

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace mt::palette {
namespace {

constexpr int editId = 1, buttonId = 10;

}

AskWindow::AskWindow(Canvas& canvas, const Theme& theme, AskEvents events)
    : canvas_(canvas), theme_(theme), events_(std::move(events)), field_(theme.field) {
    create(WS_EX_TOOLWINDOW | WS_EX_TOPMOST, WS_POPUP | WS_CLIPCHILDREN, viewClass);
}

AskWindow::~AskWindow() {
    destroy();
    if (font_) DeleteObject(font_);
}

RECT AskWindow::pixels(RectF rect) const {
    const auto value = [&](float dips) { return static_cast<LONG>(std::lround(dips * screen_.scale)); };
    return {value(rect.left), value(rect.top), value(rect.right), value(rect.bottom)};
}

HWND AskWindow::createButton(int id, const std::wstring& name) {
    const auto button = CreateWindowExW(0, L"BUTTON", name.c_str(), WS_CHILD | WS_VISIBLE | BS_OWNERDRAW, 0, 0, 0, 0,
        handle(), reinterpret_cast<HMENU>(static_cast<INT_PTR>(buttonId + id)), GetModuleHandleW(nullptr), nullptr);
    if (!button) throw std::runtime_error("CreateWindowEx BUTTON");
    const auto index = static_cast<std::size_t>(id);
    buttonHooks_[index] = {{}, 0, [this, id](UINT message, WPARAM wParam) { return key(buttonId + id, message, wParam); },
        [this, id, button](UINT message) {
            const auto hovered = view_.hovered, focused = view_.focused;
            if (message == WM_MOUSEMOVE) {
                TRACKMOUSEEVENT track{sizeof(TRACKMOUSEEVENT), TME_LEAVE, button, 0};
                TrackMouseEvent(&track);
                view_.hovered = id;
            }
            if (message == WM_MOUSELEAVE && view_.hovered == id) view_.hovered = 0;
            if (message == WM_SETFOCUS) view_.focused = id;
            if (message == WM_KILLFOCUS && view_.focused == id) view_.focused = 0;
            if (opened_ && (hovered != view_.hovered || focused != view_.focused)) render();
        }};
    hookEdit(button, &buttonHooks_[index]);
    return button;
}

void AskWindow::open(AskView view, bool secret, POINT anchor) {
    view_ = std::move(view);
    view_.live = true;
    screen_ = screenAt(anchor);
    edit_ = CreateWindowExW(0, L"EDIT", nullptr, WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL | (secret ? ES_PASSWORD : 0),
        0, 0, 0, 0, handle(), reinterpret_cast<HMENU>(static_cast<INT_PTR>(editId)), GetModuleHandleW(nullptr), nullptr);
    if (!edit_) throw std::runtime_error("CreateWindowEx EDIT");
    editHooks_ = {view_.hint, theme_.textMuted, [this](UINT message, WPARAM wParam) { return key(editId, message, wParam); }, {}};
    hookEdit(edit_, &editHooks_);
    if (secret) SendMessageW(edit_, EM_SETPASSWORDCHAR, 0x25CF, 0);
    SendMessageW(edit_, EM_LIMITTEXT, 1024, 0);
    buttons_[2] = createButton(2, view_.run);
    buttons_[3] = createButton(3, view_.cancel);
    buttons_[1] = createButton(1, view_.cancel);
    SetWindowTextW(handle(), (view_.action.title + L". " + view_.label).c_str());
    canvas_.begin({1, 1}, screen_.scale, theme_.fontSize);
    canvas_.finish();
    const auto size = askSize();
    const auto rect = pixels(placePanel({static_cast<float>(anchor.x) / screen_.scale, static_cast<float>(anchor.y) / screen_.scale},
        size, toDips(screen_.work, screen_.scale), false, false));
    decorate(theme_);
    SetWindowPos(handle(), HWND_TOPMOST, rect.left, rect.top, rect.right - rect.left, rect.bottom - rect.top, SWP_NOACTIVATE);
    layout();
    render();
    ShowWindow(handle(), SW_SHOWNOACTIVATE);
    forceForeground(handle());
    SetFocus(edit_);
    opened_ = true;
    render();
}

void AskWindow::layout() {
    const auto previous = std::exchange(font_, createFont(canvas_.font(), theme_.fontSize, screen_.scale));
    SendMessageW(edit_, WM_SETFONT, reinterpret_cast<WPARAM>(font_), TRUE);
    if (previous) DeleteObject(previous);
    const auto box = askField();
    const auto field = pixels({box.left + 10, box.top + 7, box.right - 10, box.bottom - 5});
    SetWindowPos(edit_, nullptr, field.left, field.top, field.right - field.left, field.bottom - field.top, SWP_NOZORDER | SWP_NOACTIVATE);
    for (int id = 1; id <= 3; ++id) {
        const auto rect = pixels(askButton(id));
        SetWindowPos(buttons_[static_cast<std::size_t>(id)], nullptr, rect.left, rect.top, rect.right - rect.left, rect.bottom - rect.top, SWP_NOZORDER | SWP_NOACTIVATE);
    }
}

void AskWindow::render() {
    canvas_.nativeFrame = true;
    canvas_.paint(askSize(), screen_.scale, theme_.fontSize, [&] { drawAsk(canvas_, theme_, view_); });
    canvas_.nativeFrame = false;
    InvalidateRect(handle(), nullptr, FALSE);
    for (const auto button : buttons_) if (button) InvalidateRect(button, nullptr, FALSE);
}

void AskWindow::moveFocus(bool backwards) {
    const std::array<HWND, 4> stops{edit_, buttons_[2], buttons_[3], buttons_[1]};
    const auto position = static_cast<std::size_t>(std::ranges::find(stops, GetFocus()) - stops.begin());
    SetFocus(stops[position == stops.size() ? 0 : (position + (backwards ? stops.size() - 1 : 1)) % stops.size()]);
}

void AskWindow::accept() {
    auto text = wideToUtf8(windowText(edit_)).value_or("");
    if (text.find_first_not_of(' ') == std::string::npos) {
        SetFocus(edit_);
        MessageBeep(MB_OK);
        return;
    }
    events_.accepted(std::move(text));
}

bool AskWindow::key(int id, UINT message, WPARAM wParam) {
    if (message == WM_CHAR) return wParam == 27 || wParam == L'\t' || wParam == L'\r';
    if (wParam == VK_ESCAPE) events_.closed();
    else if (wParam == VK_TAB) moveFocus(GetKeyState(VK_SHIFT) < 0);
    else if (wParam == VK_RETURN && id != buttonId + 1 && id != buttonId + 3) accept();
    else if (wParam == VK_RETURN) events_.closed();
    else return false;
    return true;
}

LRESULT AskWindow::message(UINT message, WPARAM wParam, LPARAM lParam) {
    switch (message) {
    case WM_PAINT: {
        PAINTSTRUCT paint{};
        const auto dc = BeginPaint(handle(), &paint);
        BitBlt(dc, 0, 0, canvas_.size().cx, canvas_.size().cy, canvas_.dc(), 0, 0, SRCCOPY);
        EndPaint(handle(), &paint);
        return 0;
    }
    case WM_ERASEBKGND: return 1;
    case WM_CTLCOLOREDIT: case WM_CTLCOLORSTATIC:
        SetTextColor(reinterpret_cast<HDC>(wParam), gdiColor(theme_.text));
        SetBkColor(reinterpret_cast<HDC>(wParam), gdiColor(theme_.field));
        return reinterpret_cast<LRESULT>(field_.get());
    case WM_DPICHANGED: {
        if (!opened_) return 0;
        const auto& area = *reinterpret_cast<const RECT*>(lParam);
        screen_.scale = static_cast<float>(LOWORD(wParam)) / 96;
        const auto size = pixels({0, 0, askSize().x, askSize().y});
        SetWindowPos(handle(), nullptr, area.left, area.top, size.right, size.bottom, SWP_NOZORDER | SWP_NOACTIVATE);
        layout();
        render();
        return 0;
    }
    case WM_COMMAND:
        if (HIWORD(wParam) != BN_CLICKED || LOWORD(wParam) <= buttonId || !opened_) return 0;
        if (LOWORD(wParam) == buttonId + 2) accept();
        else events_.closed();
        return 0;
    case WM_DRAWITEM: {
        const auto& item = *reinterpret_cast<DRAWITEMSTRUCT*>(lParam);
        RECT area{};
        GetWindowRect(item.hwndItem, &area);
        MapWindowPoints(nullptr, handle(), reinterpret_cast<POINT*>(&area), 2);
        BitBlt(item.hDC, 0, 0, area.right - area.left, area.bottom - area.top, canvas_.dc(), area.left, area.top, SRCCOPY);
        return TRUE;
    }
    case WM_NCHITTEST: {
        const auto hit = DefWindowProcW(handle(), message, wParam, lParam);
        POINT point{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
        ScreenToClient(handle(), &point);
        const auto header = pixels({0, 0, askSize().x - 40, 40});
        return hit == HTCLIENT && PtInRect(&header, point) ? HTCAPTION : hit;
    }
    case WM_CLOSE: events_.closed(); return 0;
    default: return Window::message(message, wParam, lParam);
    }
}

}
