#include "menu_window.h"

#include <windowsx.h>

#include <algorithm>
#include <cmath>

namespace mt::palette {

namespace {

constexpr ULONGLONG clockStep = 16, loadingDelay = 200;

}

RadialWindow::RadialWindow(const MenuEvents& events, bool hold, bool visible) : MenuWindow(events, hold, 0, visible) {}

PointF RadialWindow::relative(POINT point) const {
    return {static_cast<float>(point.x - center_.x) / screen_.scale, static_cast<float>(point.y - center_.y) / screen_.scale};
}

RadialWindow::Shown RadialWindow::snapshot() const {
    return {state_->hover, state_->fan, state_->level, state_->focus, state_->keyboard,
        model_->loading() && shownAt_ && GetTickCount64() - shownAt_ >= loadingDelay};
}

void RadialWindow::place(POINT wanted) {
    screen_ = screenAt(wanted);
    const auto& work = screen_.work;
    screen_.scale = fitScale(radialSize(state_->metrics), {static_cast<float>(work.right - work.left),
        static_cast<float>(work.bottom - work.top)}, screen_.scale);
    const float radius = state_->metrics.outerRadius() * screen_.scale;
    const auto center = fitCenter({static_cast<float>(wanted.x), static_cast<float>(wanted.y)}, radius,
        {static_cast<float>(work.left), static_cast<float>(work.top), static_cast<float>(work.right), static_cast<float>(work.bottom)});
    center_ = {std::lround(center.x), std::lround(center.y)};
    captionAbove_ = static_cast<float>(center_.y) + radius + 32 * screen_.scale > static_cast<float>(work.bottom);
    shift_ = {center_.x - wanted.x, center_.y - wanted.y};
    shiftedAt_ = GetTickCount64();
    POINT cursor{};
    carried_ = (!shift_.x && !shift_.y) || (hold_ && visible_ && GetCursorPos(&cursor) &&
        SetCursorPos(cursor.x + shift_.x, cursor.y + shift_.y));
}

void RadialWindow::open(MenuNode root, POINT wanted, bool keep) {
    const auto& options = model_->settings.root["menu"];
    const auto metric = [&](std::string_view key, double fallback, double low, double high) {
        return static_cast<float>(std::clamp(options[key].asDouble(fallback), low, high));
    };
    RadialMetrics metrics{metric("innerRadius", 36, 24, 60), metric("ringWidth", 86, 56, 110),
        metric("outerRingWidth", 76, 50, 100), static_cast<int>(std::clamp<std::int64_t>(options["maxPerRing"].asInt(8), 4, 12)),
        options["labels"].asBool(true), options["icons"].asBool(true)};
    if (!metrics.labels) metrics.icons = true;
    state_ = std::make_unique<RadialState>(std::move(root), metrics, hold_);
    dock_ = model_->dock();
    if (dock_) state_->dock = radialDock(metrics);
    shown_.reset();
    fadeAt_ = fanAt_ = 0;
    pending_.reset();
    if (!keep) place(wanted);
    lastLayout_ = state_->layout();
    openedAt_ = GetTickCount64();
    if (!visible_ || !GetCursorPos(&lastCursor_)) lastCursor_ = keep ? lastCursor_ : center_;
    if (keep) {
        previous_.assign(canvas_->pixels().begin(), canvas_->pixels().end());
        fadeAt_ = openedAt_;
        openedAt_ = 0;
    } else {
        state_->pointer(relative(lastCursor_), openedAt_);
    }
    render();
    if (opened_) return;
    reveal();
    shownAt_ = GetTickCount64();
    if (keep) openedAt_ = 0;
}

void RadialWindow::tick() {
    const auto now = GetTickCount64();
    if (closed(now)) return;
    if (!closingAt_ && visible_) {
        POINT cursor{};
        if (GetCursorPos(&cursor)) track(cursor, now);
    }
    if (opened_) refresh();
}

void RadialWindow::track(POINT cursor, ULONGLONG now) {
    if (cursor.x != lastCursor_.x || cursor.y != lastCursor_.y) state_->keyboard = false;
    lastCursor_ = cursor;
    apply(state_->pointer(relative(cursor), now));
    applyPending();
}

void RadialWindow::update(MenuNode root) {
    pending_ = std::move(root);
    applyPending();
    if (opened_) refresh();
}

void RadialWindow::applyPending() {
    if (!pending_ || !opened_ || closingAt_ || (hold_ && !state_->hover.centre)) return;
    state_->replace(*std::exchange(pending_, std::nullopt), GetTickCount64());
    shown_.reset();
}

void RadialWindow::refresh() {
    const auto now = GetTickCount64();
    const bool moving = animate_ && ((fanAt_ && now - fanAt_ <= 110) || (fadeAt_ && now - fadeAt_ <= 110));
    if (shown_ && *shown_ == snapshot() && !animating(now) && !moving) return;
    render();
}

void RadialWindow::render() {
    const auto now = GetTickCount64();
    const auto current = snapshot();
    const auto layout = state_->layout();
    if (animate_ && shown_) {
        if (shown_->level != current.level) {
            previous_.assign(canvas_->pixels().begin(), canvas_->pixels().end());
            fadeAt_ = now;
            fanAt_ = 0;
        } else if (shown_->fan != current.fan) {
            fanAt_ = now;
            fanClosing_ = current.fan.empty();
            if (fanClosing_) closingLayout_ = lastLayout_;
        }
    }
    const bool selected = shown_ && (shown_->focus != current.focus || shown_->fan != current.fan);
    shown_ = current;
    lastLayout_ = layout;

    RadialView view;
    view.cancel = label("palette.cancel");
    view.back = label("palette.back");
    if (current.loading) view.loading = label("palette.loading.context");
    else if (state_->level.empty() && !model_->tray) view.loading = model_->contextProblem();
    view.captionAbove = captionAbove_;
    if (dock_) view.dock = model_->display(*dock_);
    view.paused = model_->tray && model_->status.paused;
    auto parent = state_->keyboard ? state_->focus : state_->hover.path;
    if (!parent.empty()) parent.pop_back();
    if (state_->hover.centre && !state_->keyboard) parent = state_->level;
    if (!parent.empty()) view.breadcrumb = model_->location(state_->tree, parent, true);
    if (fanAt_ && animate_) {
        const float elapsed = static_cast<float>(now - fanAt_);
        if (fanClosing_) {
            view.fanOpacity = std::max(0.0f, 1 - elapsed / 60);
            view.closingFan = view.fanOpacity > 0;
            view.previousFan = &closingLayout_;
            if (!view.closingFan) fanAt_ = 0;
        } else {
            const float t = ease(elapsed / 90);
            view.fanOpacity = t;
            view.fanOffset = -8 * (1 - t);
            if (t >= 1) fanAt_ = 0;
        }
    }
    const auto size = radialSize(state_->metrics);
    const PointF middle{size.x / 2, size.y / 2};
    canvas_->paint(size, screen_.scale, theme_.fontSize, [&] {
        if (animate_ && !closingAt_ && openedAt_) {
            canvas_->transform(0.94f + 0.06f * ease(static_cast<float>(now - openedAt_) / 90), middle);
        }
        if (!hold_) {
            canvas_->opacity(0.008f);
            canvas_->disc(middle, state_->metrics.fanStart(), theme_.surface, theme_.surface);
            if (!layout.fan.empty()) {
                const auto& last = layout.fan.back();
                const float start = layout.fan.front().start;
                canvas_->sector(middle, {{}, start, last.start + last.sweep - start, state_->metrics.fanStart(), state_->metrics.fanEnd()},
                    theme_.surface);
            }
            canvas_->opacity(1);
        }
        drawRadial(*canvas_, theme_, *state_, view, [this](const MenuNode& node) { return model_->display(node); });
    });
    if (fadeAt_ && now - fadeAt_ < 90 && previous_.size() == canvas_->pixels().size()) {
        const auto pixels = canvas_->pixels();
        const int mix = static_cast<int>((now - fadeAt_) * 256 / 90);
        for (std::size_t i = 0; i < pixels.size(); ++i) {
            pixels[i] = static_cast<std::uint8_t>((previous_[i] * (256 - mix) + pixels[i] * mix) >> 8);
        }
    } else {
        fadeAt_ = 0;
    }
    const auto pixels = canvas_->size();
    updateLayered(*canvas_, {center_.x - pixels.cx / 2, center_.y - pixels.cy / 2}, opacity(now));
    if (selected && accessibility_) {
        const auto list = accessible();
        const auto found = std::ranges::find(list.items, true, &AccessibleItem::selected);
        if (found != list.items.end()) accessibility_->selectionChanged(static_cast<int>(found - list.items.begin()));
    }
}

void RadialWindow::apply(const Selection& selection) {
    switch (selection.effect) {
    case SelectionEffect::Run: {
        const auto node = selection.path == dockPath ? *dock_ : *nodeAt(state_->tree, selection.path);
        finish(node);
        return;
    }
    case SelectionEffect::Cancel: cancel(); return;
    case SelectionEffect::Activate:
        activate();
        applyPending();
        render();
        return;
    case SelectionEffect::Recenter:
        place(lastCursor_);
        if (!visible_ || !GetCursorPos(&lastCursor_)) lastCursor_ = center_;
        return;
    case SelectionEffect::None: return;
    }
}

void RadialWindow::release(POINT point, ULONGLONG time) {
    if (!opened_ || closingAt_ || !hold_) return;
    const auto before = relative({point.x + shift_.x, point.y + shift_.y});
    const auto after = relative(point);
    const auto from = state_->hit(before);
    const bool seen = time >= std::max(shownAt_, shiftedAt_) + noticeTime;
    const bool still = from.centre && (!carried_ || !seen);
    const auto agreed = from == state_->hit(after) ? after : PointF{};
    apply(state_->release(still ? PointF{} : time + clockStep < shiftedAt_ ? before : time > shiftedAt_ + clockStep ? after : agreed, time, seen));
}

void RadialWindow::key(WPARAM code) {
    const bool shift = GetKeyState(VK_SHIFT) < 0;
    if (code == VK_ESCAPE) cancel();
    else if (code == VK_RIGHT || code == VK_DOWN || (code == VK_TAB && !shift)) state_->step(1);
    else if (code == VK_LEFT || code == VK_UP || code == VK_TAB) state_->step(-1);
    else if (code == VK_RETURN || code == VK_SPACE) {
        if (state_->settled(GetTickCount64())) apply(state_->enter());
    }
    else if (code == VK_BACK) {
        state_->back();
        state_->keyboard = true;
    }
    if (opened_) refresh();
}

LRESULT RadialWindow::message(UINT message, WPARAM wParam, LPARAM lParam) {
    if (!state_ || !opened_ || hold_ || closingAt_) return MenuWindow::message(message, wParam, lParam);
    switch (message) {
    case WM_KEYDOWN: key(wParam); return 0;
    case WM_CHAR:
        if (wParam >= L'1' && wParam <= L'8') {
            if (state_->settled(GetTickCount64())) apply(state_->digit(static_cast<int>(wParam - L'0')));
        }
        else if (wParam > L' ' && wParam != 0x7F) events_.type(static_cast<wchar_t>(wParam));
        if (opened_) refresh();
        return 0;
    case WM_LBUTTONDOWN: pressed_ = true; return 0;
    case WM_LBUTTONUP:
        if (std::exchange(pressed_, false) && state_->settled(GetTickCount64())) {
            POINT point{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
            ClientToScreen(handle(), &point);
            apply(state_->select(state_->hit(relative(point))));
            if (opened_) refresh();
        }
        return 0;
    case WM_RBUTTONUP:
        if (state_->level.empty() && state_->fan.empty()) cancel();
        else state_->back();
        refresh();
        return 0;
    default: return MenuWindow::message(message, wParam, lParam);
    }
}

AccessibleList RadialWindow::accessible() const {
    AccessibleList result{model_->contextLine(), {}};
    if (!state_) return result;
    const auto layout = state_->layout();
    const auto current = state_->keyboard ? state_->focus : state_->hover.path;
    for (const auto* ring : {&layout.inner, &layout.fan}) {
        for (const auto& sector : *ring) {
            const auto item = model_->display(*nodeAt(state_->tree, sector.path));
            const auto middle = polar((sector.inner + sector.outer) / 2, sector.angle());
            const auto x = center_.x + std::lround(middle.x * screen_.scale);
            const auto y = center_.y + std::lround(middle.y * screen_.scale);
            const auto half = std::lround((sector.outer - sector.inner) / 3 * screen_.scale);
            result.items.push_back({item.title, item.disabled, {x - half, y - half, x + half, y + half},
                item.disabled.empty(), sector.path == current, item.submenu, sector.path == state_->fan});
        }
    }
    if (dock_ && state_->dock) {
        const auto& box = *state_->dock;
        const auto pixel = [&](LONG middle, float value) { return middle + std::lround(value * screen_.scale); };
        result.items.push_back({model_->display(*dock_).title, {}, {pixel(center_.x, box.left), pixel(center_.y, box.top),
            pixel(center_.x, box.right), pixel(center_.y, box.bottom)}, true, current == dockPath, false, false});
    }
    return result;
}

void RadialWindow::invoke(int index) {
    if (!opened_ || closingAt_ || !state_->settled(GetTickCount64())) return;
    const auto layout = state_->layout();
    const auto inner = static_cast<int>(layout.inner.size());
    if (dock_ && index == inner + static_cast<int>(layout.fan.size())) {
        apply(state_->select({dockPath, false}));
        return;
    }
    const auto& ring = index < inner ? layout.inner : layout.fan;
    const auto position = static_cast<std::size_t>(index < inner ? index : index - inner);
    if (index < 0 || position >= ring.size()) return;
    apply(state_->select({ring[position].path, false}));
    if (opened_) refresh();
}

void RadialWindow::collapse() {
    if (!opened_ || closingAt_ || state_->fan.empty()) return;
    state_->back();
    refresh();
}

}
