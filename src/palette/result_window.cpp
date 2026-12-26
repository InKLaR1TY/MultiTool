#include "result_window.h"

#include "shared/i18n.h"
#include "shared/paths.h"
#include "shared/strings.h"

#include <ole2.h>
#include <oleacc.h>
#include <shellapi.h>
#include <uxtheme.h>
#include <windowsx.h>
#include <wrl/client.h>

#include <algorithm>
#include <cmath>
#include <thread>

namespace mt::palette {
namespace {

constexpr int bodyId = 1, inputId = 2, parameterId = 3, detailsId = 4, buttonId = 10;
constexpr UINT_PTR calculateTimer = 1, appearTimer = 2;
constexpr UINT resultMessage = WM_APP + 2;

std::wstring editLines(std::wstring_view text) {
    std::wstring result;
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (text[i] == L'\n' && (!i || text[i - 1] != L'\r')) result += L'\r';
        result += text[i];
    }
    return result;
}

void nameControl(HWND control, const std::wstring& name) {
    static constexpr CLSID service{0xb5f8350b, 0x0548, 0x48b1, {0xa6, 0xee, 0x88, 0xbd, 0x00, 0xb4, 0xa5, 0xe7}};
    static constexpr GUID property{0x608d3df8, 0x8128, 0x4aa7, {0xa4, 0x28, 0xf5, 0x5e, 0x49, 0x26, 0x72, 0x91}};
    Microsoft::WRL::ComPtr<IAccPropServices> services;
    if (FAILED(CoCreateInstance(service, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&services)))) return;
    services->SetHwndPropStr(control, static_cast<DWORD>(OBJID_CLIENT), CHILDID_SELF, property, name.c_str());
}

std::filesystem::path logFile() { return localDataDir() / L"logs" / L"multitool.log"; }

}

std::optional<ActionParam> requiredParameter(const ActionInfo& info) {
    const auto found = std::ranges::find_if(info.params, [](const ActionParam& param) {
        return param.type == "string" && (param.required || param.defaultValue.isNull());
    });
    return found == info.params.end() ? std::nullopt : std::optional(*found);
}

void fillResult(const Model& model, std::string_view action, std::string_view text, ResultView& view) {
    view.counts.clear();
    view.body.clear();
    if (action == "text.count") {
        if (const auto counts = parseJson(text)) {
            for (const auto& [name, value] : counts->asObject()) {
                view.counts.emplace_back(label("text.count." + name), std::to_wstring(value.asInt()));
            }
        }
        return;
    }
    view.body = wide(text);
    if (!text.empty()) return;
    const auto* info = model.actions.find(action);
    if (info && info->result == "show") view.body = label(action == "text.diff" ? "palette.result.identical" : "palette.result.empty");
}

ResultWindow::ResultWindow(Canvas& canvas, const Model& model, const Theme& theme, ResultEvents events)
    : canvas_(canvas), model_(model), theme_(theme), events_(std::move(events)), field_(theme.field) {
    create(WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_LAYERED, WS_POPUP | WS_CLIPCHILDREN, viewClass);
}

ResultWindow::~ResultWindow() {
    destroy();
    if (font_) DeleteObject(font_);
}

RECT ResultWindow::pixels(RectF rect) const {
    const auto value = [&](float dips) { return static_cast<LONG>(std::lround(dips * screen_.scale)); };
    return {value(rect.left), value(rect.top), value(rect.right), value(rect.bottom)};
}

HWND ResultWindow::createEdit(int id, DWORD style, std::wstring_view cue, EditHooks& hooks) {
    const auto edit = CreateWindowExW(0, L"EDIT", nullptr, WS_CHILD | WS_VISIBLE | ES_MULTILINE | ES_AUTOVSCROLL | ES_NOHIDESEL | style,
        0, 0, 0, 0, handle(), reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), GetModuleHandleW(nullptr), nullptr);
    if (!edit) throw std::runtime_error("CreateWindowEx EDIT");
    hooks = {std::wstring(cue), theme_.textMuted, [this, id](UINT message, WPARAM wParam) { return key(id, message, wParam); }};
    hookEdit(edit, &hooks);
    SendMessageW(edit, WM_SETFONT, reinterpret_cast<WPARAM>(font_), FALSE);
    SendMessageW(edit, EM_LIMITTEXT, 4 * 1024 * 1024, 0);
    const auto surface = theme_.field;
    const auto brightness = ((surface >> 16) & 255) + ((surface >> 8) & 255) + (surface & 255);
    if (brightness < 384) SetWindowTheme(edit, L"DarkMode_Explorer", nullptr);
    stops_.push_back(edit);
    return edit;
}

void ResultWindow::createButton(int id, std::wstring_view name) {
    const auto button = CreateWindowExW(0, L"BUTTON", std::wstring(name).c_str(), WS_CHILD | WS_VISIBLE | BS_OWNERDRAW, 0, 0, 0, 0,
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
    buttons_[index] = button;
    stops_.push_back(button);
}

void ResultWindow::describe() {
    auto name = view_.action.title;
    if (!view_.notice.empty()) name += L". " + view_.notice;
    if (view_.error) name += L". " + view_.body;
    for (const auto& [title, value] : view_.counts) name += L". " + title + L": " + value;
    SetWindowTextW(handle(), name.c_str());
    if (buttons_[5]) SetWindowTextW(buttons_[5], label("palette.result.picker", view_.picker).c_str());
    if (parameter_) nameControl(parameter_, view_.parameter);
}

void ResultWindow::open(ResultRequest request, POINT anchor) {
    request_ = std::move(request);
    screen_ = screenAt(anchor);
    view_ = {};
    view_.manual = request_.manual;
    view_.error = !request_.errorKey.empty() && !view_.manual;
    view_.notice = request_.notice;
    view_.close = label("palette.result.close");
    view_.copy = label(view_.manual ? "palette.result.copy_result" : "palette.result.copy");
    view_.liveEdit = true;
    MenuNode node;
    node.action = node.id = node.icon = view_.manual ? "palette.input" : request_.action;
    node.titleKey = "action." + node.action;
    view_.action = model_.display(node);
    output_ = request_.text;
    if (view_.error) {
        view_.action.title = label("palette.result.failed");
        view_.body = label(request_.errorKey);
        view_.details = wide(request_.errorDetail);
        view_.detailsLabel = label("palette.result.details");
        view_.logLabel = label("palette.result.log");
        std::error_code status;
        view_.hasLog = std::filesystem::exists(logFile(), status);
    } else if (view_.manual) {
        choices_ = model_.textActions();
        if (std::ranges::find(choices_, request_.action, &ActionInfo::id) == choices_.end()) request_.action = model_.lastTextAction();
        input_ = createEdit(inputId, WS_VSCROLL, label("palette.result.input"), inputHooks_);
        nameControl(input_, label("palette.result.input"));
        createButton(5, {});
        parameter_ = createEdit(parameterId, 0, {}, parameterHooks_);
        body_ = createEdit(bodyId, WS_VSCROLL | ES_READONLY, {}, bodyHooks_);
        SetWindowTextW(input_, editLines(wide(request_.input)).c_str());
    } else {
        fillResult(model_, request_.action, output_, view_);
        if (view_.counts.empty()) body_ = createEdit(bodyId, WS_VSCROLL | ES_READONLY, {}, bodyHooks_);
    }
    if (body_) nameControl(body_, label("palette.result.output"));
    if (!view_.details.empty()) {
        createButton(4, view_.detailsLabel);
        details_ = createEdit(detailsId, WS_VSCROLL | ES_READONLY, {}, detailsHooks_);
        nameControl(details_, view_.detailsLabel);
        SetWindowTextW(details_, editLines(view_.details).c_str());
    }
    if (!view_.error || view_.hasLog) createButton(3, view_.error ? view_.logLabel : view_.close);
    createButton(2, view_.error ? view_.close : view_.copy);
    createButton(1, view_.close);
    measure();
    const auto work = toDips(screen_.work, screen_.scale);
    const auto bounds = placePanel({static_cast<float>(anchor.x) / screen_.scale, static_cast<float>(anchor.y) / screen_.scale},
        size_, work, false, false);
    decorate(theme_);
    const auto rect = pixels(bounds);
    SetLayeredWindowAttributes(handle(), 0, animationsEnabled(theme_) ? 0 : 255, LWA_ALPHA);
    SetWindowPos(handle(), HWND_TOPMOST, rect.left, rect.top, rect.right - rect.left, rect.bottom - rect.top, SWP_NOACTIVATE);
    if (view_.manual) calculate();
    layout();
    showBody();
    render();
    ShowWindow(handle(), SW_SHOWNOACTIVATE);
    forceForeground(handle());
    describe();
    SetFocus(input_ ? input_ : body_ ? body_ : buttons_[2]);
    opened_ = true;
    render();
    openedAt_ = GetTickCount64();
    SetTimer(handle(), appearTimer, USER_TIMER_MINIMUM, nullptr);
}

void ResultWindow::measure() {
    canvas_.begin({1, 1}, screen_.scale, theme_.fontSize);
    canvas_.finish();
    size_ = resultSize(canvas_, view_);
    const auto scale = fitScale({size_.x + 16, size_.y + 16}, {static_cast<float>(screen_.work.right - screen_.work.left),
        static_cast<float>(screen_.work.bottom - screen_.work.top)}, screen_.scale);
    if (scale == screen_.scale && font_) return;
    screen_.scale = scale;
    const auto previous = std::exchange(font_, createFont(canvas_.font(true), 13 * theme_.fontSize / 14, scale));
    for (const auto edit : {body_, input_, parameter_, details_}) {
        if (edit) SendMessageW(edit, WM_SETFONT, reinterpret_cast<WPARAM>(font_), TRUE);
    }
    if (previous) DeleteObject(previous);
}

void ResultWindow::rescale(UINT dpi, const RECT& suggested) {
    screen_ = screenAt({(suggested.left + suggested.right) / 2, (suggested.top + suggested.bottom) / 2});
    screen_.scale = static_cast<float>(dpi) / 96;
    DeleteObject(std::exchange(font_, nullptr));
    measure();
    const auto rect = pixels({0, 0, size_.x, size_.y});
    SetWindowPos(handle(), nullptr, suggested.left, suggested.top, rect.right, rect.bottom, SWP_NOZORDER | SWP_NOACTIVATE);
    layout();
    showBody();
    render();
}

void ResultWindow::moveFocus(bool backwards) {
    std::vector<HWND> visible;
    std::ranges::copy_if(stops_, std::back_inserter(visible), [](HWND stop) { return GetWindowLongPtrW(stop, GWL_STYLE) & WS_VISIBLE; });
    if (visible.empty()) return;
    const auto count = visible.size();
    const auto position = static_cast<std::size_t>(std::ranges::find(visible, GetFocus()) - visible.begin());
    SetFocus(visible[position == count ? 0 : (position + (backwards ? count - 1 : 1)) % count]);
}

void ResultWindow::drawButton(const DRAWITEMSTRUCT& item) const {
    RECT area{};
    GetWindowRect(item.hwndItem, &area);
    MapWindowPoints(nullptr, handle(), reinterpret_cast<POINT*>(&area), 2);
    BitBlt(item.hDC, 0, 0, area.right - area.left, area.bottom - area.top, canvas_.dc(), area.left, area.top, SRCCOPY);
}

void ResultWindow::layout() {
    const auto place = [&](HWND edit, RectF area, float x, float y, bool visible) {
        if (!edit) return;
        const auto rect = pixels({area.left + x, area.top + y, area.right - 2, area.bottom - 2});
        SetWindowPos(edit, nullptr, rect.left, rect.top, rect.right - rect.left, rect.bottom - rect.top,
            SWP_NOZORDER | SWP_NOACTIVATE | (visible ? SWP_SHOWWINDOW : SWP_HIDEWINDOW));
    };
    place(body_, resultBody(view_, size_), 10, 8, view_.counts.empty());
    place(input_, {14, 40, size_.x - 14, 174}, 10, 8, true);
    place(parameter_, resultParameter(size_), 10, 7, view_.hasParameter);
    place(details_, resultDetails(view_, size_), 0, 0, view_.detailOpen);
    for (int id = 1; id <= 5; ++id) {
        const auto button = buttons_[static_cast<std::size_t>(id)];
        if (!button) continue;
        const auto rect = pixels(resultButton(view_, size_, id));
        SetWindowPos(button, nullptr, rect.left, rect.top, rect.right - rect.left, rect.bottom - rect.top, SWP_NOZORDER | SWP_NOACTIVATE);
    }
}

void ResultWindow::showBody() {
    if (!body_ || !view_.counts.empty()) return;
    SetWindowTextW(body_, editLines(view_.body).c_str());
    for (const auto edit : {body_, input_}) {
        if (!edit) continue;
        ShowScrollBar(edit, SB_VERT, FALSE);
        RECT area{};
        SendMessageW(edit, EM_GETRECT, 0, reinterpret_cast<LPARAM>(&area));
        const auto dc = GetDC(edit);
        const auto old = SelectObject(dc, font_);
        TEXTMETRICW metrics{};
        GetTextMetricsW(dc, &metrics);
        SelectObject(dc, old);
        ReleaseDC(edit, dc);
        const auto lines = SendMessageW(edit, EM_GETLINECOUNT, 0, 0);
        ShowScrollBar(edit, SB_VERT, lines * metrics.tmHeight > area.bottom - area.top + 2);
    }
}

void ResultWindow::render() {
    canvas_.nativeFrame = true;
    canvas_.paint(size_, screen_.scale, theme_.fontSize, [&] { drawResult(canvas_, theme_, view_, size_); });
    canvas_.nativeFrame = false;
    InvalidateRect(handle(), nullptr, FALSE);
    for (const auto button : buttons_) if (button) InvalidateRect(button, nullptr, FALSE);
}

void ResultWindow::calculate() {
    const auto* info = model_.actions.find(request_.action);
    if (!info) return;
    MenuNode node;
    node.action = node.id = info->id;
    node.titleKey = "action." + info->id;
    view_.picker = model_.display(node).title;
    const auto required = requiredParameter(*info);
    if (view_.hasParameter != required.has_value()) {
        view_.hasParameter = required.has_value();
        layout();
    }
    ActionContext context;
    context.kind = ContextKind::Text;
    context.text = wideToUtf8(windowText(input_)).value_or("");
    Json params = model_.parameters(info->id);
    if (required) {
        view_.parameter = parameterHooks_.cue = label("text.param." + required->id);
        const auto value = wideToUtf8(windowText(parameter_)).value_or("");
        InvalidateRect(parameter_, nullptr, TRUE);
        if (!value.empty()) params[required->id] = value;
        else if (params[required->id].asString().empty()) context.text.clear();
    }
    describe();
    ++generation_;
    if (context.text.empty()) {
        output_.clear();
        view_.body.clear();
        view_.counts.clear();
        layout();
        showBody();
        render();
        return;
    }
    const auto window = handle();
    const auto* actions = &model_.actions;
    std::thread([window, actions, id = info->id, context = std::move(context), params = std::move(params), generation = generation_] {
        auto result = std::make_unique<ActionResult>(actions->run(id, context, params));
        if (PostMessageW(window, resultMessage, generation, reinterpret_cast<LPARAM>(result.get()))) (void)result.release();
    }).detach();
}

void ResultWindow::chooseAction() {
    const auto menu = CreatePopupMenu();
    const Brush background(theme_.surface);
    MENUINFO info{};
    info.cbSize = sizeof(info);
    info.fMask = MIM_BACKGROUND | MIM_STYLE;
    info.dwStyle = MNS_NOCHECK;
    info.hbrBack = background.get();
    SetMenuInfo(menu, &info);
    for (std::size_t i = 0; i < choices_.size(); ++i) {
        AppendMenuW(menu, MF_OWNERDRAW, i + 1, reinterpret_cast<const wchar_t*>(i));
    }
    const auto area = pixels(resultPicker(view_, size_));
    POINT point{area.left, area.bottom};
    ClientToScreen(handle(), &point);
    const auto chosen = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_LEFTALIGN | TPM_TOPALIGN, point.x, point.y, 0, handle(), nullptr);
    DestroyMenu(menu);
    if (!chosen) return;
    request_.action = choices_[static_cast<std::size_t>(chosen - 1)]->id;
    calculate();
    render();
}

void ResultWindow::copy() {
    if (view_.error) return;
    auto text = output_;
    if (!view_.counts.empty()) {
        text.clear();
        for (const auto& [name, value] : view_.counts) text += (text.empty() ? "" : "\r\n") + wideToUtf8(name + L": " + value).value_or("");
    }
    if (!text.empty()) events_.copy(std::move(text));
}

void ResultWindow::press(int button) {
    if (button == 5) chooseAction();
    else if (button == 1 || (button == 2 && view_.error) || (button == 3 && !view_.error)) events_.closed();
    else if (button == 2) copy();
    else if (button == 3) ShellExecuteW(handle(), L"open", logFile().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    else if (button == 4) {
        view_.detailOpen = !view_.detailOpen;
        measure();
        const auto rect = pixels({0, 0, size_.x, size_.y});
        RECT frame{};
        GetWindowRect(handle(), &frame);
        const auto top = std::max(screen_.work.top, std::min(frame.top, screen_.work.bottom - rect.bottom));
        SetWindowPos(handle(), nullptr, frame.left, top, rect.right, rect.bottom, SWP_NOZORDER | SWP_NOACTIVATE);
        layout();
        render();
    }
}

bool ResultWindow::key(int id, UINT message, WPARAM wParam) {
    const bool control = GetKeyState(VK_CONTROL) < 0;
    if (message == WM_CHAR) return wParam == 27 || wParam == L'\t' || (wParam == L'\r' && id != inputId) || (control && wParam == L'\n');
    if (wParam == VK_ESCAPE) {
        events_.closed();
        return true;
    }
    if (wParam == VK_TAB) {
        moveFocus(GetKeyState(VK_SHIFT) < 0);
        return true;
    }
    if (wParam == VK_RETURN && id > buttonId) {
        press(id - buttonId);
        return true;
    }
    if (wParam == VK_RETURN && (id != inputId || control)) {
        if (view_.error) events_.closed();
        else copy();
        return true;
    }
    if (wParam == VK_F4 && view_.manual) {
        chooseAction();
        return true;
    }
    if (wParam == 'A' && control && id && id < buttonId) {
        SendMessageW(GetFocus(), EM_SETSEL, 0, -1);
        return true;
    }
    if (wParam == 'C' && control && id != inputId && id != parameterId && id != detailsId) {
        DWORD first = 0, last = 0;
        if (body_) SendMessageW(body_, EM_GETSEL, reinterpret_cast<WPARAM>(&first), reinterpret_cast<LPARAM>(&last));
        if (first != last) return false;
        copy();
        return true;
    }
    return false;
}

LRESULT ResultWindow::message(UINT message, WPARAM wParam, LPARAM lParam) {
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
    case WM_DPICHANGED:
        if (opened_) rescale(LOWORD(wParam), *reinterpret_cast<const RECT*>(lParam));
        return 0;
    case WM_COMMAND:
        if (HIWORD(wParam) == BN_CLICKED && LOWORD(wParam) > buttonId && opened_) {
            press(LOWORD(wParam) - buttonId);
            return 0;
        }
        if (HIWORD(wParam) == EN_CHANGE && opened_ && (LOWORD(wParam) == inputId || LOWORD(wParam) == parameterId)) {
            SetTimer(handle(), calculateTimer, 150, nullptr);
        }
        return 0;
    case WM_TIMER:
        if (wParam == calculateTimer) {
            KillTimer(handle(), calculateTimer);
            calculate();
        } else if (wParam == appearTimer) {
            const float progress = animationsEnabled(theme_) ? static_cast<float>(GetTickCount64() - openedAt_) / 90 : 1.0f;
            SetLayeredWindowAttributes(handle(), 0, static_cast<BYTE>(std::lround(ease(progress) * 255)), LWA_ALPHA);
            if (progress >= 1) KillTimer(handle(), appearTimer);
        }
        return 0;
    case resultMessage: {
        const std::unique_ptr<ActionResult> result(reinterpret_cast<ActionResult*>(lParam));
        if (wParam != generation_) return 0;
        output_ = result->ok ? result->text : std::string{};
        fillResult(model_, request_.action, output_, view_);
        if (!result->ok) view_.body = label(result->errorKey);
        describe();
        layout();
        showBody();
        render();
        return 0;
    }
    case WM_MEASUREITEM: {
        auto& item = *reinterpret_cast<MEASUREITEMSTRUCT*>(lParam);
        item.itemHeight = static_cast<UINT>(std::lround(28 * screen_.scale));
        item.itemWidth = static_cast<UINT>(std::lround(240 * screen_.scale));
        return TRUE;
    }
    case WM_DRAWITEM: {
        const auto& item = *reinterpret_cast<DRAWITEMSTRUCT*>(lParam);
        if (item.CtlType == ODT_BUTTON) {
            drawButton(item);
            return TRUE;
        }
        const bool selected = (item.itemState & ODS_SELECTED) != 0;
        const Brush background(selected ? theme_.surfaceSelected : theme_.surface);
        FillRect(item.hDC, &item.rcItem, background.get());
        MenuNode node;
        node.action = node.id = choices_.at(item.itemData)->id;
        node.titleKey = "action." + node.action;
        const auto title = model_.display(node).title;
        const auto font = createFont(canvas_.font(), theme_.fontSize, screen_.scale);
        const auto old = SelectObject(item.hDC, font);
        SetBkMode(item.hDC, TRANSPARENT);
        SetTextColor(item.hDC, gdiColor(activeTheme(theme_, selected).text));
        auto area = item.rcItem;
        area.left += std::lround(12 * screen_.scale);
        DrawTextW(item.hDC, title.c_str(), -1, &area, DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS);
        SelectObject(item.hDC, old);
        DeleteObject(font);
        return TRUE;
    }
    case WM_NCHITTEST: {
        const auto hit = DefWindowProcW(handle(), message, wParam, lParam);
        POINT point{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
        ScreenToClient(handle(), &point);
        const auto header = pixels({0, 0, size_.x - 40, 40});
        return hit == HTCLIENT && PtInRect(&header, point) ? HTCAPTION : hit;
    }
    case WM_KEYDOWN: key(0, message, wParam); return 0;
    case WM_CLOSE: events_.closed(); return 0;
    default: return Window::message(message, wParam, lParam);
    }
}

ToastWindow::ToastWindow(Canvas& canvas, const Theme& theme, std::function<void()> closed)
    : canvas_(canvas), theme_(theme), closed_(std::move(closed)) {
    create(WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW | WS_EX_TOPMOST, WS_POPUP, viewClass);
    animate_ = animationsEnabled(theme);
}

void ToastWindow::open(ToastView view, POINT cursor) {
    view_ = std::move(view);
    const auto name = view_.title + (view_.preview.empty() ? L"" : L": " + view_.preview);
    SetWindowTextW(handle(), name.c_str());
    const auto screen = screenAt(cursor);
    scale_ = screen.scale;
    canvas_.begin({1, 1}, scale_, theme_.fontSize);
    canvas_.finish();
    const auto size = toastSize(canvas_, view_);
    const auto margin = std::lround(16 * scale_);
    const auto right = screen.work.right - std::lround(size.x * scale_);
    const auto bottom = screen.work.bottom - std::lround(size.y * scale_);
    origin_ = {std::max(screen.work.left, std::min(cursor.x + margin, right)), std::max(screen.work.top, std::min(cursor.y + margin, bottom))};
    openedAt_ = GetTickCount64();
    render(animate_ ? 0.0f : 1.0f);
    ShowWindow(handle(), SW_SHOWNOACTIVATE);
    SetTimer(handle(), 1, USER_TIMER_MINIMUM, nullptr);
}

void ToastWindow::render(float opacity) {
    const auto size = toastSize(canvas_, view_);
    canvas_.paint(size, scale_, theme_.fontSize, [&] { drawToast(canvas_, theme_, size, view_); });
    updateLayered(canvas_, origin_, opacity);
}

LRESULT ToastWindow::message(UINT message, WPARAM wParam, LPARAM lParam) {
    if (message != WM_TIMER) return Window::message(message, wParam, lParam);
    const float elapsed = static_cast<float>(GetTickCount64() - openedAt_);
    if (progress()) {
        if (animate_) {
            view_.turn = std::fmod(elapsed * 0.36f, 360.0f);
            render(ease(elapsed / 90));
        }
        return 0;
    }
    const float stay = 90 + (view_.kind == ToastKind::Success ? 1200.0f : 3500.0f);
    if (elapsed >= stay + (animate_ ? 160 : 0)) {
        KillTimer(handle(), 1);
        ShowWindow(handle(), SW_HIDE);
        closed_();
    } else if (animate_ && elapsed <= 120) {
        render(ease(elapsed / 90));
    } else if (animate_ && elapsed > stay) {
        render(1 - (elapsed - stay) / 160);
    }
    return 0;
}

}
