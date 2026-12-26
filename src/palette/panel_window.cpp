#include "menu_window.h"

#include "shared/strings.h"

#include <windowsx.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace mt::palette {

PanelWindow::PanelWindow(const MenuEvents& events, MenuStyle style, bool hold, bool visible)
    : MenuWindow(events, hold, WS_CLIPCHILDREN, visible), style_(style) {}

PanelWindow::~PanelWindow() {
    destroy();
    if (font_) DeleteObject(font_);
}

void PanelWindow::open(MenuNode root, POINT wanted, Placement placement, std::wstring query) {
    root_ = style_ == MenuStyle::Grid ? paginate(std::move(root), 12, 12) : std::move(root);
    anchor_ = wanted;
    pending_.reset();
    index_.reset();
    screen_ = screenAt(wanted);
    screen_.scale = fitScale({panelLimit(style_, theme_).x + 16, panelLimit(style_, theme_).y + 16},
        {static_cast<float>(screen_.work.right - screen_.work.left), static_cast<float>(screen_.work.bottom - screen_.work.top)}, screen_.scale);
    view_ = {};
    view_.hold = hold_;
    dock_ = model_->dock();
    if (dock_) view_.dock = model_->display(*dock_);
    view_.query = std::move(query);
    view_.placeholder = label("palette.search");
    view_.footer = label("palette.footer");
    view_.release = label("palette.footer.hold");
    level_.clear();
    decorate(theme_);
    rebuild(true);
    layoutWindow(placement, true);
    openedAt_ = GetTickCount64();
    moveWindow(openedAt_);
    render();
    reveal();
    shownAt_ = GetTickCount64();
    if (!hold_) createEdit();
}

void PanelWindow::append(std::wstring_view text) {
    if (!edit_) return;
    SendMessageW(edit_, EM_SETSEL, view_.query.size(), static_cast<LPARAM>(view_.query.size()));
    SendMessageW(edit_, EM_REPLACESEL, FALSE, reinterpret_cast<LPARAM>(std::wstring(text).c_str()));
}

void PanelWindow::takeKeys(HWND source) {
    if (!edit_) return;
    std::vector<MSG> keys;
    MSG key{};
    while (PeekMessageW(&key, source, WM_KEYFIRST, WM_KEYLAST, PM_REMOVE)) keys.push_back(key);
    for (const auto& entry : keys) PostMessageW(edit_, entry.message, entry.wParam, entry.lParam);
}

void PanelWindow::update(MenuNode root) {
    pending_ = std::move(root);
    applyPending();
}

bool PanelWindow::moved(POINT point) const {
    return std::hypot(static_cast<float>(point.x - anchor_.x), static_cast<float>(point.y - anchor_.y)) > 6 * screen_.scale;
}

void PanelWindow::applyPending() {
    if (!pending_ || !opened_ || closingAt_) return;
    POINT cursor{};
    if (hold_ && visible_ && GetCursorPos(&cursor) && moved(cursor)) return;
    auto root = *std::exchange(pending_, std::nullopt);
    if (style_ == MenuStyle::Grid) root = paginate(std::move(root), 12, 12);
    MenuPath path;
    for (const int index : level_) {
        path.push_back(index);
        const auto* old = nodeAt(root_, path);
        const auto* next = nodeAt(root, path);
        if (old && next && old->id == next->id && !next->children.empty()) continue;
        level_.clear();
        break;
    }
    const auto ids = [&] {
        std::vector<std::pair<std::string, bool>> result;
        for (const auto& node : nodes_) result.emplace_back(node.id, node.params["ui.disabled"].asString().empty());
        return result;
    };
    const auto before = ids();
    const auto* selected = row(view_.state.selected);
    const auto id = selected ? selected->id : std::string{};
    root_ = std::move(root);
    index_.reset();
    rebuild(false);
    const auto found = std::ranges::find(nodes_, id, &MenuNode::id);
    if (found != nodes_.end()) view_.state.selected = static_cast<int>(found - nodes_.begin()) + (view_.answer ? 1 : 0);
    if (style_ == MenuStyle::List) view_.state.makeVisible(view_.count());
    if (ids() != before) {
        rebuiltAt_ = GetTickCount64();
        view_.state.hovered = -1;
    }
    render();
}

void PanelWindow::createEdit() {
    if (style_ != MenuStyle::List || edit_) return;
    const auto dips = [&](float value) { return static_cast<int>(std::lround(value * screen_.scale)); };
    edit_ = CreateWindowExW(0, L"EDIT", view_.query.c_str(), WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL,
        dips(40), dips(12), dips(520 - 54), dips(21), handle(), reinterpret_cast<HMENU>(1), GetModuleHandleW(nullptr), nullptr);
    if (!edit_) return;
    font_ = createFont(canvas_->font(), 15 * theme_.fontSize / 14, screen_.scale);
    brush_ = std::make_unique<Brush>(theme_.surface);
    hooks_ = {view_.placeholder, theme_.textMuted, [this](UINT message, WPARAM wParam) {
        if (message == WM_KEYDOWN) return key(wParam);
        return wParam == L'\r' || wParam == L'\t' || wParam == 27;
    }};
    hookEdit(edit_, &hooks_);
    SendMessageW(edit_, WM_SETFONT, reinterpret_cast<WPARAM>(font_), FALSE);
    SendMessageW(edit_, EM_LIMITTEXT, 512, 0);
    SendMessageW(edit_, EM_SETSEL, view_.query.size(), static_cast<LPARAM>(view_.query.size()));
    view_.liveEdit = true;
    if (visible_) SetFocus(edit_);
    render();
}

void PanelWindow::rebuild(bool reset) {
    nodes_.clear();
    paths_.clear();
    view_.rows.clear();
    view_.answer.reset();
    view_.empty = label(view_.query.find_first_not_of(L' ') != view_.query.npos &&
        view_.query[view_.query.find_first_not_of(L' ')] == L'=' ? "palette.empty.expression" : "palette.empty");
    if (reset) view_.state = {};
    const auto query = view_.query.find_first_not_of(L' ') == view_.query.npos ? std::wstring{} : view_.query;
    if (!query.empty()) {
        if (!index_) index_ = model_->searchIndex(root_);
        view_.answer = model_->answer(query);
        for (auto& found : model_->search(query, *index_)) {
            auto item = model_->display(found.node);
            item.secondary = std::move(found.location);
            item.emphasis = std::move(found.emphasis);
            view_.rows.push_back(std::move(item));
            nodes_.push_back(std::move(found.node));
            paths_.push_back(std::move(found.path));
        }
    } else if (const auto* parent = nodeAt(root_, level_)) {
        for (std::size_t i = 0; i < parent->children.size(); ++i) {
            view_.rows.push_back(model_->display(parent->children[i]));
            nodes_.push_back(parent->children[i]);
            auto path = level_;
            path.push_back(static_cast<int>(i));
            paths_.push_back(std::move(path));
        }
    }
    view_.breadcrumb = query.empty() && !level_.empty();
    view_.context = view_.breadcrumb ? model_->location(root_, level_, false) : model_->contextLine();
    view_.state.selected = std::clamp(view_.state.selected, 0, std::max(0, view_.count() - 1));
    if (style_ == MenuStyle::List) view_.state.makeVisible(view_.count());
}

void PanelWindow::layoutWindow(Placement placement, bool first) {
    const auto size = panelSize(style_, view_, theme_);
    const auto work = toDips(screen_.work, screen_.scale);
    if (first) {
        const PointF point{static_cast<float>(anchor_.x) / screen_.scale, static_cast<float>(anchor_.y) / screen_.scale};
        bounds_ = placePanel(point, size, work, style_ == MenuStyle::Grid, placement == Placement::Morph);
        above_ = placement == Placement::Cursor && style_ == MenuStyle::List && bounds_.bottom <= point.y;
        return;
    }
    if (above_) bounds_.top = bounds_.bottom - size.y;
    else bounds_.bottom = bounds_.top + size.y;
    const float over = std::max(0.0f, bounds_.bottom - (work.bottom - 8));
    const float shift = std::max(-over, std::min(0.0f, work.top + 8 - bounds_.top));
    bounds_.top += shift;
    bounds_.bottom += shift;
    if (bounds_.top < work.top + 8) {
        bounds_.bottom += work.top + 8 - bounds_.top;
        bounds_.top = work.top + 8;
    }
}

void PanelWindow::moveWindow(ULONGLONG now) {
    const float offset = animate_ && !closingAt_ ? 4 * (1 - ease(static_cast<float>(now - openedAt_) / 90)) : 0;
    const auto pixels = [&](float value) { return static_cast<int>(std::lround(value * screen_.scale)); };
    SetWindowPos(handle(), HWND_TOPMOST, pixels(bounds_.left), pixels(bounds_.top + offset),
        pixels(bounds_.right - bounds_.left), pixels(bounds_.bottom - bounds_.top), SWP_NOACTIVATE);
    SetLayeredWindowAttributes(handle(), 0, static_cast<BYTE>(std::lround(opacity(now) * 255)), LWA_ALPHA);
}

void PanelWindow::render() {
    const auto size = panelSize(style_, view_, theme_);
    if (std::abs(size.y - (bounds_.bottom - bounds_.top)) > 0.01f) {
        layoutWindow(Placement::Cursor, false);
        moveWindow(GetTickCount64());
    }
    canvas_->nativeFrame = true;
    canvas_->paint(size, screen_.scale, theme_.fontSize, [&] { drawPanel(*canvas_, theme_, style_, view_); });
    canvas_->nativeFrame = false;
    InvalidateRect(handle(), nullptr, FALSE);
    UpdateWindow(handle());
}

void PanelWindow::hoverAt(POINT client) {
    const PointF point{static_cast<float>(client.x) / screen_.scale, static_cast<float>(client.y) / screen_.scale};
    const int hovered = panelHit(style_, view_, theme_, point);
    if (hovered == view_.state.hovered) return;
    view_.state.hovered = hovered;
    render();
}

void PanelWindow::tick() {
    const auto now = GetTickCount64();
    if (closed(now)) return;
    if (hold_ && visible_ && !closingAt_) {
        POINT point{};
        GetCursorPos(&point);
        ScreenToClient(handle(), &point);
        hoverAt(point);
        applyPending();
    }
    if (animating(now)) moveWindow(now);
}

void PanelWindow::scroll(int rows) {
    const int last = std::max(0, view_.count() - 10);
    const int first = std::clamp(view_.state.first + rows, 0, last);
    if (style_ != MenuStyle::List || !last) return;
    view_.state.first = first;
    view_.state.selected = std::clamp(view_.state.selected, first, std::min(first + 9, view_.count() - 1));
    view_.showScroll = true;
    SetTimer(handle(), scrollTimer, 800, nullptr);
    render();
}

void PanelWindow::select(int dx, int dy) {
    if (style_ == MenuStyle::Grid) view_.state.moveGrid(dx, dy, view_.count(), dock_.has_value());
    else view_.state.moveList(dy, view_.count(), dock_.has_value());
    view_.state.hovered = -1;
    if (view_.count() > 10 && style_ == MenuStyle::List) {
        view_.showScroll = true;
        SetTimer(handle(), scrollTimer, 800, nullptr);
    }
    render();
    if (accessibility_) accessibility_->selectionChanged(std::min(view_.state.selected, view_.count()));
}

const MenuNode* PanelWindow::row(int index) const {
    if (view_.answer) --index;
    return index >= 0 && index < static_cast<int>(nodes_.size()) ? &nodes_[static_cast<std::size_t>(index)] : nullptr;
}

void PanelWindow::enter(const MenuPath& path) {
    level_ = path;
    if (!view_.query.empty()) setQuery({});
    rebuild(true);
    render();
}

void PanelWindow::choose(int index) {
    if (dock_ && opened_ && !closingAt_ && index == dockRow) {
        finish(MenuNode(*dock_));
        return;
    }
    if (closingAt_ || !opened_ || index < 0 || index >= view_.count() || !settled(GetTickCount64())) return;
    if (view_.answer && index == 0) {
        if (view_.answer->error) return;
        opened_ = false;
        events_.copy(view_.answer->copy);
        return;
    }
    const auto node = *row(index);
    if (!node.params["ui.disabled"].asString().empty()) return;
    if (node.children.empty()) {
        finish(node);
        return;
    }
    auto path = paths_[static_cast<std::size_t>(index - (view_.answer ? 1 : 0))];
    if (path.empty()) {
        root_.children.push_back(node);
        path = {static_cast<int>(root_.children.size()) - 1};
    }
    enter(path);
}

void PanelWindow::back() {
    if (level_.empty()) return;
    const int previous = level_.back();
    level_.pop_back();
    rebuild(true);
    view_.state.selected = std::min(previous, std::max(0, view_.count() - 1));
    if (style_ == MenuStyle::List) view_.state.makeVisible(view_.count());
    render();
}

void PanelWindow::setQuery(std::wstring query) {
    view_.query = std::move(query);
    if (edit_) SetWindowTextW(edit_, view_.query.c_str());
}

bool PanelWindow::key(WPARAM code) {
    const bool control = GetKeyState(VK_CONTROL) < 0;
    const bool list = style_ == MenuStyle::List;
    const auto submenu = [&] {
        const auto* node = row(view_.state.selected);
        return node && !node->children.empty();
    };
    switch (code) {
    case VK_ESCAPE:
        if (list && !view_.query.empty()) {
            setQuery({});
            rebuild(true);
            render();
        } else {
            cancel();
        }
        return true;
    case VK_UP: select(0, -1); return true;
    case VK_DOWN: select(0, 1); return true;
    case VK_PRIOR: case VK_NEXT:
        if (list && view_.count()) {
            const int target = std::clamp(view_.state.selected + (code == VK_NEXT ? 10 : -10), 0, view_.count() - 1);
            select(0, target - view_.state.selected);
        }
        return true;
    case VK_RETURN: choose(view_.state.selected); return true;
    case VK_TAB:
        if (submenu()) choose(view_.state.selected);
        return true;
    case VK_LEFT:
        if (list) return false;
        select(-1, 0);
        return true;
    case VK_RIGHT:
        if (!list) {
            select(1, 0);
            return true;
        }
        if (!submenu() || LOWORD(SendMessageW(edit_, EM_GETSEL, 0, 0)) < view_.query.size()) return false;
        choose(view_.state.selected);
        return true;
    case VK_BACK:
        if (list && !view_.query.empty()) return false;
        back();
        return true;
    default:
        if (control && list && code >= '1' && code <= '9') {
            choose(view_.state.first + static_cast<int>(code - '1'));
            return true;
        }
        return false;
    }
}

void PanelWindow::release(POINT point, ULONGLONG time) {
    if (!opened_ || closingAt_ || !hold_) return;
    const bool away = moved(point);
    const bool seen = time >= std::max(shownAt_, rebuiltAt_) + noticeTime;
    POINT client = point;
    ScreenToClient(handle(), &client);
    hoverAt(client);
    const int hovered = view_.state.hovered;
    const auto* node = hovered == dockRow && dock_ ? &*dock_ : row(hovered);
    if (away && seen && node && node->children.empty() && node->params["ui.disabled"].asString().empty()) {
        finish(MenuNode(*node));
        return;
    }
    RECT area{};
    GetWindowRect(handle(), &area);
    if (away && !PtInRect(&area, point)) {
        cancel();
        return;
    }
    view_.hold = false;
    if (away && hovered >= 0) view_.state.selected = hovered;
    activate();
    createEdit();
    applyPending();
    if (away && hovered >= 0 && row(hovered) && !row(hovered)->children.empty()) choose(hovered);
    else render();
}

LRESULT PanelWindow::message(UINT message, WPARAM wParam, LPARAM lParam) {
    switch (message) {
    case WM_PAINT: {
        PAINTSTRUCT paint{};
        const auto dc = BeginPaint(handle(), &paint);
        if (canvas_ && opened_) BitBlt(dc, 0, 0, canvas_->size().cx, canvas_->size().cy, canvas_->dc(), 0, 0, SRCCOPY);
        EndPaint(handle(), &paint);
        return 0;
    }
    case WM_CTLCOLOREDIT:
        SetTextColor(reinterpret_cast<HDC>(wParam), gdiColor(theme_.text));
        SetBkColor(reinterpret_cast<HDC>(wParam), gdiColor(theme_.surface));
        return reinterpret_cast<LRESULT>(brush_->get());
    case WM_COMMAND:
        if (reinterpret_cast<HWND>(lParam) == edit_ && HIWORD(wParam) == EN_CHANGE && opened_) {
            auto text = windowText(edit_);
            if (text != view_.query) {
                view_.query = std::move(text);
                rebuild(true);
                render();
                if (accessibility_ && view_.count()) accessibility_->selectionChanged(0);
            }
        }
        return 0;
    case WM_SETFOCUS:
        if (edit_) SetFocus(edit_);
        return 0;
    default: break;
    }
    if (!opened_ || closingAt_) return MenuWindow::message(message, wParam, lParam);
    switch (message) {
    case WM_TIMER:
        if (wParam != scrollTimer) break;
        KillTimer(handle(), scrollTimer);
        view_.showScroll = false;
        render();
        return 0;
    case WM_MOUSEWHEEL: {
        scroll(GET_WHEEL_DELTA_WPARAM(wParam) > 0 ? -3 : 3);
        return 0;
    }
    case WM_MOUSEMOVE: {
        TRACKMOUSEEVENT track{sizeof(TRACKMOUSEEVENT), TME_LEAVE, handle(), 0};
        TrackMouseEvent(&track);
        if (!hold_) hoverAt({GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)});
        return 0;
    }
    case WM_MOUSELEAVE:
        if (!hold_ && view_.state.hovered >= 0) {
            view_.state.hovered = -1;
            render();
        }
        return 0;
    case WM_LBUTTONUP: {
        if (hold_) return 0;
        const PointF point{static_cast<float>(GET_X_LPARAM(lParam)) / screen_.scale, static_cast<float>(GET_Y_LPARAM(lParam)) / screen_.scale};
        const int index = panelHit(style_, view_, theme_, point);
        const float top = style_ == MenuStyle::Grid ? 0.0f : 44.0f;
        if (index >= 0) choose(index);
        else if (view_.breadcrumb && point.y >= top && point.y < top + 32) back();
        return 0;
    }
    case WM_RBUTTONUP:
        if (level_.empty()) cancel();
        else back();
        return 0;
    case WM_KEYDOWN:
        if (key(wParam)) return 0;
        break;
    case WM_CHAR:
        if (style_ != MenuStyle::Grid || hold_) return 0;
        if (wParam >= L'1' && wParam <= L'9') choose(static_cast<int>(wParam - L'1'));
        else if (wParam > L' ' && wParam != 0x7F) events_.type(static_cast<wchar_t>(wParam));
        return 0;
    default: break;
    }
    return MenuWindow::message(message, wParam, lParam);
}

AccessibleList PanelWindow::accessible() const {
    AccessibleList result{view_.context, {}};
    POINT origin{};
    ClientToScreen(handle(), &origin);
    for (int i = 0; i < view_.count(); ++i) {
        AccessibleItem item;
        item.selected = i == view_.state.selected;
        if (view_.answer && i == 0) {
            item.name = view_.answer->value;
            item.help = view_.answer->expression;
            item.enabled = !view_.answer->error;
        } else {
            const auto& entry = view_.rows[static_cast<std::size_t>(i - (view_.answer ? 1 : 0))];
            item.name = entry.title;
            item.help = entry.disabled.empty() ? entry.secondary : entry.disabled;
            item.enabled = entry.disabled.empty();
            item.submenu = entry.submenu;
        }
        const auto& state = view_.state;
        if (style_ == MenuStyle::Grid || (i >= state.first && i < state.first + 10)) {
            const auto rect = panelRow(style_, view_, theme_, i);
            item.bounds = {origin.x + std::lround(rect.left * screen_.scale), origin.y + std::lround(rect.top * screen_.scale),
                origin.x + std::lround(rect.right * screen_.scale), origin.y + std::lround(rect.bottom * screen_.scale)};
        }
        result.items.push_back(std::move(item));
    }
    if (view_.dock) {
        const auto rect = panelDock(style_, panelSize(style_, view_, theme_));
        AccessibleItem item;
        item.name = view_.dock->title;
        item.selected = view_.state.selected == dockRow;
        item.enabled = true;
        item.bounds = {origin.x + std::lround(rect.left * screen_.scale), origin.y + std::lround(rect.top * screen_.scale),
            origin.x + std::lround(rect.right * screen_.scale), origin.y + std::lround(rect.bottom * screen_.scale)};
        result.items.push_back(std::move(item));
    }
    return result;
}

void PanelWindow::invoke(int index) { choose(view_.dock && index == view_.count() ? dockRow : index); }

}
