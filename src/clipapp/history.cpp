#include "history.h"

#include "shared/i18n.h"
#include "shared/ipc.h"
#include "shared/strings.h"
#include "text/text.h"

#include <windowsx.h>

#include <algorithm>
#include <array>
#include <cmath>

namespace mt::clipapp {
namespace {

using screenapp::label;
using screenapp::wide;

constexpr std::array<std::string_view, 5> filters{"all", "text", "image", "files", "pinned"};
constexpr std::array<std::string_view, 9> transforms{"text.upper", "text.lower", "text.sentence", "text.title", "text.layout", "text.trim", "text.join_lines", "text.typography", "text.translit"};

bool inside(D2D1_RECT_F area, POINT point) { return point.x >= area.left && point.x < area.right && point.y >= area.top && point.y < area.bottom; }

std::wstring collapsed(std::string_view text, std::size_t limit) {
    std::wstring result;
    bool space = false;
    for (const auto ch : wide(text)) {
        if (iswspace(ch)) {
            space = !result.empty();
            continue;
        }
        if (space) result += L' ';
        space = false;
        result += ch;
        if (result.size() >= limit) break;
    }
    return result;
}

std::wstring firstNames(std::string_view paths) {
    std::wstring result;
    int count = 0;
    std::size_t place = 0;
    while (place < paths.size() && count < 6) {
        const auto end = std::min(paths.find('\n', place), paths.size());
        result += (count++ ? L", " : L"") + std::filesystem::path(wide(paths.substr(place, end - place))).filename().native();
        place = end + 1;
    }
    return result;
}

}

History::History(Settings settings, clip::Store& store, HWND target)
    : settings_(std::move(settings)), theme_(settings_.theme()), store_(store), paster_(target), field_(theme_.field) {
    consent_ = !settings_.root["clipboard"]["enabled"].asBool();
    open(0, {}, false);
    SetWindowLongPtrW(handle(), GWL_STYLE, GetWindowLongPtrW(handle(), GWL_STYLE) | WS_CLIPCHILDREN);
    SetWindowTextW(handle(), label("action.clip.history").c_str());
    place();
    decorate(theme_);
    edit_ = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | ES_AUTOHSCROLL, 0, 0, 10, 10, handle(), nullptr, GetModuleHandleW(nullptr), nullptr);
    font_ = palette::createFont(L"Segoe UI", 14, scale_);
    SendMessageW(edit_, WM_SETFONT, reinterpret_cast<WPARAM>(font_), FALSE);
    hooks_.cue = label("clip.search");
    hooks_.cueColor = theme_.textMuted;
    hooks_.key = [this](UINT message, WPARAM wParam) { return key(message, wParam); };
    palette::hookEdit(edit_, &hooks_);
    SetWindowPos(edit_, nullptr, static_cast<int>(unit(42)), static_cast<int>(unit(21)), static_cast<int>(width_ - unit(60)), static_cast<int>(unit(22)), SWP_NOZORDER);
    for (const auto name : filters) tabs_.push_back(painter_.measure(label("clip.filter." + std::string(name)), unit(13)).width + unit(20));
    filter();
}

History::~History() {
    destroy();
    DeleteObject(font_);
}

void History::place() {
    POINT cursor{};
    GetCursorPos(&cursor);
    const auto screen = palette::screenAt(cursor);
    scale_ = screen.scale;
    heights_.clear();
    width_ = std::round(std::min(unit(480), static_cast<float>(screen.work.right - screen.work.left)));
    height_ = std::round(std::min(unit(consent_ ? 340.f : 580.f), static_cast<float>(screen.work.bottom - screen.work.top)));
    const LONG width = static_cast<LONG>(width_), height = static_cast<LONG>(height_);
    const LONG left = std::clamp<LONG>(cursor.x - width / 2, screen.work.left, screen.work.right - width);
    const LONG top = std::clamp<LONG>(cursor.y - height / 3, screen.work.top, screen.work.bottom - height);
    SetWindowPos(handle(), HWND_TOPMOST, left, top, width, height, SWP_NOACTIVATE);
}

void History::run() {
    paintNow();
    ShowWindow(edit_, consent_ ? SW_HIDE : SW_SHOW);
    ShowWindow(handle(), SW_SHOW);
    palette::forceForeground(handle());
    SetFocus(consent_ ? handle() : edit_);
    MSG message{};
    while (!done_ && GetMessageW(&message, nullptr, 0, 0) > 0) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
}

void History::filter() {
    const auto query = edit_ ? palette::windowText(edit_) : std::wstring();
    shown_.clear();
    for (const auto& item : store_.items()) if (clip::matches(item, filters[tab_], query)) shown_.push_back(&item);
    if (tab_ != 4) std::ranges::stable_partition(shown_, [](const clip::Item* item) { return item->pinned; });
    std::erase_if(marked_, [&](const std::string& id) { return std::ranges::find(shown_, id, &clip::Item::id) == shown_.end(); });
    select(std::clamp(selected_, 0, std::max(0, static_cast<int>(shown_.size()) - 1)));
}

void History::reload() {
    shown_.clear();
    const bool read = store_.reload();
    filter();
    if (!read) screenapp::notify("clip.error.store", {}, true);
}

float History::rowHeight(const clip::Item& item) {
    const auto found = heights_.find(item.id);
    if (found != heights_.end()) return found->second;
    const auto text = item.kind == "image" ? std::wstring() : item.kind == "files" ? firstNames(item.preview) : collapsed(item.preview, 300);
    const bool narrow = painter_.measure(text, unit(13)).width < listArea().right - listArea().left - unit(60);
    return heights_.emplace(item.id, unit(item.kind == "image" ? 104.f : narrow ? 48.f : 64.f)).first->second;
}

D2D1_RECT_F History::listArea() const { return {unit(8), unit(92), width_ - unit(8), height_ - unit(48)}; }

D2D1_RECT_F History::tab(int index) const {
    float left = unit(12);
    for (int i = 0; i < index; ++i) left += tabs_[i] + unit(2);
    return {left, unit(56), left + tabs_[index], unit(84)};
}

D2D1_RECT_F History::consentButton(int index) const {
    const float top = height_ - unit(56);
    return index == 0 ? D2D1::RectF(unit(24), top, unit(164), top + unit(36)) : D2D1::RectF(unit(174), top, unit(300), top + unit(36));
}

std::vector<History::Row> History::rows() {
    std::vector<Row> result;
    const auto area = listArea();
    float y = area.top - offset_;
    for (std::size_t i = 0; i < shown_.size() && y < area.bottom; ++i) {
        const float height = rowHeight(*shown_[i]);
        if (y + height > area.top) result.push_back({{area.left, y, area.right, y + height}, i});
        y += height;
    }
    return result;
}

void History::select(int index) {
    selected_ = index;
    float top = 0, total = 0;
    for (std::size_t i = 0; i < shown_.size(); ++i) {
        if (static_cast<int>(i) == index) top = total;
        total += rowHeight(*shown_[i]);
    }
    const auto area = listArea();
    const float view = area.bottom - area.top;
    if (const auto* item = current()) {
        if (top < offset_) offset_ = top;
        if (top + rowHeight(*item) > offset_ + view) offset_ = top + rowHeight(*item) - view;
    }
    offset_ = std::clamp(offset_, 0.f, std::max(0.f, total - view));
    refresh();
}

const clip::Item* History::current() const {
    return selected_ >= 0 && selected_ < static_cast<int>(shown_.size()) ? shown_[static_cast<std::size_t>(selected_)] : nullptr;
}

std::vector<std::string> History::chosen() const {
    if (!marked_.empty()) return marked_;
    const auto* item = current();
    return item ? std::vector{item->id} : std::vector<std::string>();
}

std::wstring History::meta(const clip::Item& item) const {
    const auto age = std::max<std::int64_t>(0, clip::unixNow() - item.time);
    auto text = age < 60 ? label("clip.now") : age < 3600 ? label("clip.minutes", std::to_wstring(age / 60)) :
        age < 86400 ? label("clip.hours", std::to_wstring(age / 3600)) : label("clip.days", std::to_wstring(age / 86400));
    auto source = wide(item.source);
    if (source.size() > 4 && equalsIgnoreCase(std::wstring_view(source).substr(source.size() - 4), L".exe")) source.resize(source.size() - 4);
    if (!source.empty()) text = source + L" · " + text;
    if (item.kind == "files" && item.count > 1) text = label("clip.files", std::to_wstring(item.count)) + L" · " + text;
    return text;
}

ID2D1Bitmap* History::picture(screen::Painter& painter, const clip::Item& item) {
    const auto found = pictures_.find(item.id);
    if (found != pictures_.end()) return found->second.Get();
    Microsoft::WRL::ComPtr<ID2D1Bitmap> bitmap;
    if (const auto data = store_.thumbnail(item.id)) {
        const auto* first = reinterpret_cast<const std::byte*>(data->data());
        if (auto image = screen::decode({first, first + data->size()})) {
            for (auto& color : image->pixels) {
                const std::uint32_t alpha = color >> 24;
                std::uint32_t result = 0xFF;
                for (const int shift : {16, 8, 0}) result = result << 8 | (((color >> shift) & 255) * alpha + 255 * (255 - alpha)) / 255;
                color = result;
            }
            bitmap = painter.bitmap(*image);
        }
    }
    return pictures_.emplace(item.id, bitmap).first->second.Get();
}

void History::drawRow(screen::Painter& painter, const Row& row) {
    const auto& item = *shown_[row.index];
    const bool active = static_cast<int>(row.index) == selected_;
    const D2D1_RECT_F area{row.area.left, row.area.top + unit(1), row.area.right, row.area.bottom - unit(1)};
    if (active || static_cast<int>(row.index) == hovered_) painter.fill(area, active ? theme_.surfaceSelected : theme_.surfaceHover, 1, unit(6));
    const float left = area.left + unit(12), right = area.right - unit(40);
    float text = left;
    if (const auto place = std::ranges::find(marked_, item.id); place != marked_.end()) {
        const float size = unit(22);
        const D2D1_RECT_F badge{left, area.top + unit(8), left + size, area.top + unit(8) + size};
        painter.fill(badge, theme_.accentFill, 1, size / 2);
        painter.text(std::to_wstring(place - marked_.begin() + 1), badge, unit(12), theme_.onAccent, true, true);
        text += size + unit(8);
    }
    const D2D1_RECT_F body{text, area.top + unit(6), right, area.bottom - unit(20)};
    if (item.kind == "image") {
        if (auto* bitmap = picture(painter, item)) {
            const auto size = bitmap->GetSize();
            const float ratio = std::min({(body.right - body.left) / size.width, (body.bottom - body.top) / size.height, scale_});
            const D2D1_RECT_F target{body.left, body.top, body.left + size.width * ratio, body.top + size.height * ratio};
            painter.target()->DrawBitmap(bitmap, target);
            painter.frame(target, theme_.border, 1);
        }
    } else {
        painter.target()->PushAxisAlignedClip(body, D2D1_ANTIALIAS_MODE_ALIASED);
        painter.paragraph(item.kind == "files" ? firstNames(item.preview) : collapsed(item.preview, 300), body, unit(13), theme_.text);
        painter.target()->PopAxisAlignedClip();
    }
    painter.target()->PushAxisAlignedClip(D2D1::RectF(left, area.top, right, area.bottom), D2D1_ANTIALIAS_MODE_ALIASED);
    painter.text(meta(item), {left, area.bottom - unit(20), right, area.bottom - unit(3)}, unit(11), theme_.textMuted);
    painter.target()->PopAxisAlignedClip();
    if (item.pinned || active || static_cast<int>(row.index) == hovered_)
        painter.icon("clip.pinned", {area.right - unit(30), area.top + unit(8)}, unit(18), item.pinned ? theme_.accentFg : theme_.textMuted);
}

void History::drawConsent(screen::Painter& painter) {
    painter.icon("clip.history", {unit(24), unit(24)}, unit(26), theme_.accentFg);
    painter.text(label("clip.consent.title"), {unit(60), unit(24), width_, unit(50)}, unit(17), theme_.text, false, true);
    painter.paragraph(label("clip.consent.text"), {unit(24), unit(66), width_ - unit(24), height_ - unit(64)}, unit(13.5f), theme_.text);
    for (int i = 0; i < 2; ++i) {
        const auto area = consentButton(i);
        painter.fill(area, i == 0 ? hovered_ == 0 ? theme_.accentFillHover : theme_.accentFill : hovered_ == 1 ? theme_.surfaceHover : theme_.surface, 1, unit(6));
        if (i == 1) painter.frame(area, theme_.borderControl, 1, unit(6));
        painter.text(label(i == 0 ? "clip.consent.enable" : "clip.consent.later"), area, unit(14), i == 0 ? theme_.onAccent : theme_.text, true);
    }
}

void History::draw(screen::Painter& painter) {
    painter.target()->Clear(D2D1::ColorF(theme_.surface));
    if (consent_) return drawConsent(painter);
    const D2D1_RECT_F field{unit(12), unit(12), width_ - unit(12), unit(50)};
    painter.fill(field, theme_.field, 1, unit(6));
    painter.frame(field, theme_.accentFill, 1, unit(6));
    painter.icon("ui.search", {unit(19), unit(22)}, unit(18), theme_.textMuted);
    for (int i = 0; i < static_cast<int>(filters.size()); ++i) {
        const auto area = tab(i);
        if (i == tab_) painter.fill(area, theme_.surfaceSelected, 1, unit(5));
        painter.text(label("clip.filter." + std::string(filters[i])), area, unit(13), i == tab_ ? theme_.text : theme_.textMuted, true);
    }
    const auto list = listArea();
    painter.target()->PushAxisAlignedClip(list, D2D1_ANTIALIAS_MODE_ALIASED);
    for (const auto& row : rows()) drawRow(painter, row);
    painter.target()->PopAxisAlignedClip();
    if (shown_.empty()) painter.text(label(store_.items().empty() ? "clip.empty" : "clip.nothing"), list, unit(14), theme_.textMuted, true);
    painter.line({0, height_ - unit(46)}, {width_, height_ - unit(46)}, theme_.border, 1);
    auto hint = marked_.empty() ? label("clip.hint") : label("clip.marked", std::to_wstring(marked_.size()));
    if (settings_.root["clipboard"]["paused"].asBool()) hint = label("clip.paused_hint") + L". " + hint;
    painter.paragraph(hint, {unit(16), height_ - unit(40), width_ - unit(16), height_ - unit(4)}, unit(12), theme_.textMuted);
}

void History::mark(const std::string& id) {
    if (const auto found = std::ranges::find(marked_, id); found != marked_.end()) marked_.erase(found);
    else marked_.push_back(id);
    refresh();
}

void History::finish(bool plain, std::string_view transform) {
    if (done_) return;
    std::vector<clip::Content> contents;
    for (const auto& id : chosen()) if (auto content = store_.content(id)) contents.push_back(std::move(*content));
    if (contents.empty()) return screenapp::notify("clip.error.store", {}, true);
    if (!transform.empty()) {
        auto whole = joined(contents);
        if (!whole) return;
        ActionRegistry registry;
        registerTextActions(registry);
        ActionContext context;
        context.kind = ContextKind::Text;
        context.text = whole->text;
        const auto outcome = registry.run(transform, context, Json::Object{});
        if (!outcome.ok) return screenapp::notify(outcome.errorKey, {}, true);
        clip::Content changed;
        changed.text = outcome.text;
        contents = {std::move(changed)};
    }
    busy_ = done_ = true;
    const auto ids = chosen();
    ShowWindow(handle(), SW_HIDE);
    paster_.paste(handle(), contents, plain);
    if (ids.size() == 1 && transform.empty()) store_.touch(ids.front());
}

void History::erase() {
    const auto ids = chosen();
    if (ids.empty()) return;
    shown_.clear();
    const bool removed = store_.remove(ids);
    marked_.clear();
    reload();
    if (!removed) screenapp::notify("clip.error.store", {}, true);
}

void History::copyOnly() {
    if (done_) return;
    const auto ids = chosen();
    std::vector<clip::Content> contents;
    for (const auto& id : ids) if (auto content = store_.content(id)) contents.push_back(std::move(*content));
    if (contents.empty()) return;
    const auto whole = contents.size() == 1 ? std::optional(contents.front()) : joined(contents);
    if (!whole) return;
    if (!clip::put(handle(), *whole, false, false)) return screenapp::notify("clip.error.clipboard", {}, true);
    done_ = true;
}

void History::queue() {
    const auto ids = chosen();
    if (ids.empty()) return;
    if (!store_.queue(ids)) return reload();
    busy_ = done_ = true;
    screenapp::notify("clip.queued", std::to_wstring(ids.size()));
}

void History::enable() {
    std::string error;
    if (!settings_.update([](Json& root) {
        root["clipboard"]["enabled"] = true;
        root["clipboard"]["paused"] = false;
    }, &error)) return screenapp::notify("clip.error.store", {}, true);
    for (int attempt = 0; attempt < 3; ++attempt) {
        const auto reply = pipeRequest("settings_changed");
        if (reply.ok || !reply.error.starts_with("pipe.")) break;
        Sleep(150);
    }
    consent_ = false;
    hovered_ = -1;
    place();
    SetWindowPos(edit_, nullptr, static_cast<int>(unit(42)), static_cast<int>(unit(21)), static_cast<int>(width_ - unit(60)), static_cast<int>(unit(22)), SWP_NOZORDER | SWP_SHOWWINDOW);
    SetFocus(edit_);
    reload();
}

bool History::key(UINT message, WPARAM wParam) {
    const bool control = GetKeyState(VK_CONTROL) < 0, shift = GetKeyState(VK_SHIFT) < 0;
    if (message == WM_CHAR) return wParam == VK_RETURN || wParam == VK_ESCAPE || wParam == VK_TAB || wParam == 16 || wParam == 17 || wParam == 10 ||
        wParam == 127 || (wParam == VK_SPACE && control);
    const auto page = std::max(1, static_cast<int>((listArea().bottom - listArea().top) / unit(62)) - 1);
    const int last = std::max(0, static_cast<int>(shown_.size()) - 1);
    switch (wParam) {
    case VK_ESCAPE:
        if (!marked_.empty()) marked_.clear();
        else if (GetWindowTextLengthW(edit_)) SetWindowTextW(edit_, L"");
        else done_ = true;
        filter();
        return true;
    case VK_RETURN:
        if (control) copyOnly();
        else finish(shift);
        return true;
    case VK_DOWN: select(std::min(last, selected_ + 1)); return true;
    case VK_UP: select(std::max(0, selected_ - 1)); return true;
    case VK_NEXT: select(std::min(last, selected_ + page)); return true;
    case VK_PRIOR: select(std::max(0, selected_ - page)); return true;
    case VK_TAB:
        tab_ = (tab_ + (shift ? 4 : 1)) % 5;
        selected_ = 0;
        filter();
        return true;
    case VK_DELETE:
        if (!control) return false;
        erase();
        return true;
    case VK_SPACE:
        if (!control) return false;
        if (const auto* item = current()) mark(item->id);
        return true;
    case 'P':
        if (!control) return false;
        if (const auto* item = current()) {
            const auto id = item->id;
            store_.pin(id, !item->pinned);
            reload();
        }
        return true;
    case 'Q':
        if (!control) return false;
        queue();
        return true;
    default: return false;
    }
}

void History::click(POINT point, bool control) {
    if (consent_) {
        if (inside(consentButton(0), point)) enable();
        else if (inside(consentButton(1), point)) done_ = true;
        return;
    }
    for (int i = 0; i < static_cast<int>(filters.size()); ++i) if (inside(tab(i), point)) {
        tab_ = i;
        selected_ = 0;
        return filter();
    }
    if (!inside(listArea(), point)) return;
    for (const auto& row : rows()) {
        if (!inside(row.area, point)) continue;
        const auto item = *shown_[row.index];
        select(static_cast<int>(row.index));
        if (point.x > row.area.right - unit(38) && point.y < row.area.top + unit(34)) {
            store_.pin(item.id, !item.pinned);
            return reload();
        }
        if (control) return mark(item.id);
        marked_.clear();
        return finish(GetKeyState(VK_SHIFT) < 0);
    }
}

void History::menu(POINT point) {
    if (consent_ || !inside(listArea(), point)) return;
    for (const auto& row : rows()) if (inside(row.area, point)) select(static_cast<int>(row.index));
    const auto* item = current();
    if (!item) return;
    const auto id = item->id;
    const bool pinned = item->pinned;
    if (std::ranges::find(marked_, id) == marked_.end()) marked_.clear();
    const auto list = CreatePopupMenu(), kinds = CreatePopupMenu();
    const auto add = [](HMENU target, UINT number, std::string_view text, std::wstring_view keys = {}) {
        auto title = label(text);
        if (!keys.empty()) title += L"\t" + std::wstring(keys);
        AppendMenuW(target, MF_STRING, number, title.c_str());
    };
    add(list, 1, "clip.menu.paste", L"Enter");
    add(list, 2, "clip.menu.plain", L"Shift+Enter");
    for (std::size_t i = 0; i < transforms.size(); ++i) add(kinds, static_cast<UINT>(100 + i), "action." + std::string(transforms[i]));
    AppendMenuW(list, MF_POPUP | (item->kind == "text" ? 0u : MF_GRAYED), reinterpret_cast<UINT_PTR>(kinds), label("clip.menu.as").c_str());
    add(list, 3, "clip.menu.copy", L"Ctrl+Enter");
    AppendMenuW(list, MF_SEPARATOR, 0, nullptr);
    add(list, 4, "clip.menu.mark", L"Ctrl+Space");
    add(list, 5, "clip.menu.queue", L"Ctrl+Q");
    add(list, 6, pinned ? "clip.menu.unpin" : "clip.menu.pin", L"Ctrl+P");
    add(list, 7, "clip.menu.delete", L"Ctrl+Delete");
    ClientToScreen(handle(), &point);
    busy_ = true;
    const auto picked = TrackPopupMenu(list, TPM_RETURNCMD | TPM_RIGHTBUTTON, point.x, point.y, 0, handle(), nullptr);
    busy_ = false;
    DestroyMenu(list);
    if (picked >= 100) finish(false, transforms[static_cast<std::size_t>(picked - 100)]);
    else if (picked == 1 || picked == 2) finish(picked == 2);
    else if (picked == 3) copyOnly();
    else if (picked == 4) mark(id);
    else if (picked == 5) queue();
    else if (picked == 6) {
        store_.pin(id, !pinned);
        reload();
    } else if (picked == 7) erase();
    else if (GetForegroundWindow() != handle()) done_ = true;
}

LRESULT History::message(UINT message, WPARAM wParam, LPARAM lParam) {
    POINT point{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
    switch (message) {
    case WM_ACTIVATE:
        if (LOWORD(wParam) == WA_INACTIVE && !busy_ && IsWindowVisible(handle())) {
            done_ = true;
            PostMessageW(handle(), WM_NULL, 0, 0);
        } else if (LOWORD(wParam) != WA_INACTIVE && !consent_ && edit_) SetFocus(edit_);
        return 0;
    case WM_COMMAND:
        if (HIWORD(wParam) == EN_CHANGE) {
            selected_ = 0;
            offset_ = 0;
            filter();
        }
        return 0;
    case WM_CTLCOLOREDIT:
        SetBkColor(reinterpret_cast<HDC>(wParam), palette::gdiColor(theme_.field));
        SetTextColor(reinterpret_cast<HDC>(wParam), palette::gdiColor(theme_.text));
        return reinterpret_cast<LRESULT>(field_.get());
    case WM_MOUSEWHEEL: {
        offset_ -= static_cast<float>(GET_WHEEL_DELTA_WPARAM(wParam)) / WHEEL_DELTA * unit(80);
        float total = 0;
        for (const auto* item : shown_) total += rowHeight(*item);
        offset_ = std::clamp(offset_, 0.f, std::max(0.f, total - (listArea().bottom - listArea().top)));
        refresh();
        return 0;
    }
    case WM_MOUSEMOVE: {
        int now = -1;
        if (consent_) { for (int i = 0; i < 2; ++i) if (inside(consentButton(i), point)) now = i; }
        else if (inside(listArea(), point)) for (const auto& row : rows()) if (inside(row.area, point)) now = static_cast<int>(row.index);
        if (now != hovered_) {
            hovered_ = now;
            refresh();
        }
        return 0;
    }
    case WM_LBUTTONUP: click(point, GetKeyState(VK_CONTROL) < 0); break;
    case WM_RBUTTONUP: menu(point); break;
    case WM_KEYDOWN:
        if (consent_ && wParam == VK_RETURN) enable();
        else if (consent_ && wParam == VK_ESCAPE) done_ = true;
        break;
    case WM_CLOSE: done_ = true; break;
    default: return Surface::message(message, wParam, lParam);
    }
    if (done_) PostMessageW(handle(), WM_NULL, 0, 0);
    return 0;
}

}
