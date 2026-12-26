#include "state.h"

#include <algorithm>
#include <cmath>

namespace mt {
namespace {

constexpr std::uint64_t noticeTime = 150;

std::uint64_t elapsed(std::uint64_t now, std::uint64_t since) { return now > since ? now - since : 0; }

bool unseen(const std::optional<std::uint64_t>& since, std::uint64_t now) {
    return since && elapsed(now, *since) < noticeTime;
}

bool samePath(const MenuNode& first, const MenuNode& second, const MenuPath& path) {
    MenuPath current;
    for (const int index : path) {
        current.push_back(index);
        const auto* left = nodeAt(first, current);
        const auto* right = nodeAt(second, current);
        if (!left || !right || left->id != right->id) return false;
    }
    return true;
}

}

RadialState::RadialState(MenuNode root, RadialMetrics options, bool isHold)
    : tree(paginate(std::move(root), options.maxPerRing, std::min(8, options.maxPerRing))),
      metrics(options), hold(isHold) {
    if (!tree.children.empty()) focus = {0};
}

MenuPath RadialState::openPath() const {
    return fan.empty() ? level : fan;
}

RadialLayout RadialState::layout() const {
    return layoutRadial(tree, metrics, openPath());
}

HitResult RadialState::hit(PointF relative) const {
    if (dock && std::hypot(relative.x - (dock->left + dock->right) / 2, relative.y - (dock->top + dock->bottom) / 2) <=
        (dock->right - dock->left) / 2) return {dockPath, false};
    return hold ? hitTest(layout(), relative) : shapeTest(layout(), relative);
}

bool RadialState::settled(std::uint64_t now) const { return !unseen(contentSince_, now); }

void RadialState::focusRing() {
    focus = level;
    focus.push_back(0);
}

void RadialState::replace(MenuNode root, std::uint64_t now) {
    auto next = paginate(std::move(root), metrics.maxPerRing, std::min(8, metrics.maxPerRing));
    const auto opens = [&](const MenuPath& path) {
        const auto* node = nodeAt(next, path);
        return samePath(tree, next, path) && node && !node->children.empty();
    };
    const auto displayed = [&] {
        std::vector<std::pair<std::string, bool>> items;
        const auto rings = layout();
        for (const auto* ring : {&rings.inner, &rings.fan}) {
            for (const auto& sector : *ring) items.emplace_back(nodeAt(tree, sector.path)->id, disabled(sector.path));
        }
        return items;
    };
    const auto before = displayed();
    const bool keepLevel = level.empty() || opens(level);
    const bool keepFan = keepLevel && !fan.empty() && opens(fan);
    const bool keepFocus = focus == dockPath || (keepLevel && samePath(tree, next, focus));
    tree = std::move(next);
    if (!keepLevel) level.clear();
    if (!keepFan) fan.clear();
    if (tree.children.empty()) focus.clear();
    else if (!keepFocus || focus.empty()) focusRing();
    else if (fan.empty() && focus.size() > level.size() + 1) focus.resize(level.size() + 1);
    if (displayed() == before) return;
    contentSince_ = now;
    resetPointer();
}

bool RadialState::disabled(const MenuPath& path) const {
    const auto item = nodeAt(tree, path);
    return item && !item->params["ui.disabled"].asString().empty();
}

void RadialState::open(const MenuPath& path, bool selectFirst) {
    fan = path;
    if (!selectFirst) return;
    focus = fan;
    focus.push_back(0);
}

void RadialState::resetPointer() {
    hover = {};
    target_ = {};
    targetSince_ = 0;
}

Selection RadialState::pointer(PointF relative, std::uint64_t now) {
    if (keyboard && !hold) return {};
    const float distance = std::hypot(relative.x, relative.y);
    const auto hit = this->hit(relative);
    if (hit != target_) {
        target_ = hit;
        targetSince_ = now;
    }
    hover = hit;
    leftCentre_ = leftCentre_ || !hit.centre;
    const auto dwell = elapsed(now, targetSince_);
    if (hit.centre) {
        if (!fan.empty() && dwell >= 150) {
            focus = fan;
            fan.clear();
        }
        if (hold && leftCentre_ && !level.empty() && dwell >= 400) {
            back(true);
            levelSince_ = now;
            target_ = hit;
            targetSince_ = now;
        }
        return {};
    }
    if (hit.path.empty()) return {};
    if (hit.path == dockPath) {
        if (!hold) focus = dockPath;
        return {};
    }
    const auto* node = nodeAt(tree, hit.path);
    if (!node) return {};
    const bool submenu = !node->children.empty() && !disabled(hit.path);
    if (!hold) focus = hit.path;
    if (hit.path.size() == level.size() + 1) {
        const bool outward = distance >= metrics.innerEdge();
        const bool follow = outward && (hold || (!fan.empty() && fan != hit.path));
        if (fan != hit.path && (distance < metrics.innerEdge() - 8 || outward)) {
            fan.clear();
        }
        if (submenu && (dwell >= 220 || follow)) {
            const bool changed = fan != hit.path;
            open(hit.path, false);
            if (changed) fanSince_ = now;
            if (changed && outward) hover = this->hit(relative);
        }
    } else if (submenu && hold && distance >= metrics.outerRadius()) {
        level = hit.path;
        fan.clear();
        focusRing();
        resetPointer();
        levelSince_ = now;
        leftCentre_ = false;
        return {SelectionEffect::Recenter, {}};
    }
    return {};
}

Selection RadialState::release(PointF relative, std::uint64_t now, bool seen) {
    const auto target = hit(relative);
    if (unseen(levelSince_, now) || (!seen && !target.centre && !target.path.empty())) {
        const auto& pointed = target.path;
        if (!pointed.empty()) focus = pointed;
        hold = false;
        return {SelectionEffect::Activate, pointed};
    }
    const auto opened = fan;
    const auto change = pointer(relative, now);
    if (change.effect == SelectionEffect::Recenter) {
        hold = false;
        return {SelectionEffect::Activate, {}};
    }
    if (fan != opened && !fan.empty()) {
        hold = false;
        focus = fan;
        focus.push_back(0);
        return {SelectionEffect::Activate, {}};
    }
    const auto hit = hover;
    if (hit.centre || hit.path.empty()) return {SelectionEffect::Cancel, {}};
    if (hit.path == dockPath) return {SelectionEffect::Run, dockPath};
    const auto* node = nodeAt(tree, hit.path);
    if (!node) return {SelectionEffect::Cancel, {}};
    const bool visible = settled(now) && (hit.path.size() < level.size() + 2 || !unseen(fanSince_, now));
    if (visible && node->children.empty() && !disabled(hit.path)) return {SelectionEffect::Run, hit.path};
    hold = false;
    if (hit.path.size() == level.size() + 1 && !node->children.empty() && !disabled(hit.path)) {
        open(hit.path, true);
    } else {
        focus = hit.path;
    }
    return {SelectionEffect::Activate, {}};
}

Selection RadialState::select(HitResult hit) {
    if (hit.centre) {
        if (level.empty()) return {SelectionEffect::Cancel, {}};
        back(true);
        return {};
    }
    if (hit.path.empty()) return {SelectionEffect::Cancel, {}};
    if (hit.path == dockPath) return {SelectionEffect::Run, dockPath};
    if (disabled(hit.path)) return {};
    const auto* node = nodeAt(tree, hit.path);
    if (!node) return {};
    if (node->children.empty()) return {SelectionEffect::Run, hit.path};
    if (hit.path.size() == level.size() + 1) {
        open(hit.path, true);
    } else {
        level = hit.path;
        fan.clear();
        focusRing();
        resetPointer();
    }
    keyboard = true;
    return {};
}

Selection RadialState::digit(int number) {
    const auto rings = layout();
    const auto& ring = rings.fan.empty() ? rings.inner : rings.fan;
    if (number < 1 || static_cast<std::size_t>(number) > ring.size()) return {};
    focus = ring[static_cast<std::size_t>(number - 1)].path;
    return enter();
}

Selection RadialState::enter() {
    keyboard = true;
    if (focus.empty()) return {};
    return select({focus, false});
}

void RadialState::step(int direction) {
    const auto rings = layout();
    std::vector<MenuPath> stops;
    for (const auto& sector : rings.fan.empty() ? rings.inner : rings.fan) stops.push_back(sector.path);
    if (dock) stops.push_back(dockPath);
    if (stops.empty()) return;
    keyboard = true;
    const auto found = std::ranges::find(stops, focus);
    const int count = static_cast<int>(stops.size());
    const int position = found == stops.end() ? (direction < 0 ? 0 : -1) : static_cast<int>(found - stops.begin());
    focus = stops[static_cast<std::size_t>((position + direction + count) % count)];
}

void RadialState::back(bool levelOnly) {
    if (!levelOnly && !fan.empty()) {
        focus = fan;
    } else if (level.size() >= 2) {
        focus = level;
        focus.pop_back();
        level.resize(level.size() - 2);
    }
    fan.clear();
    resetPointer();
}

void PanelState::moveList(int delta, int count, bool dock) {
    if (dock && delta) {
        if (selected != dockRow && (count <= 0 || selected + delta < 0 || selected + delta >= count)) {
            selected = dockRow;
            return;
        }
        if (selected == dockRow) {
            if (count <= 0) return;
            selected = delta > 0 ? 0 : count - 1;
            makeVisible(count);
            return;
        }
    }
    if (count <= 0) return;
    selected = ((selected + delta) % count + count) % count;
    makeVisible(count);
}

void PanelState::makeVisible(int count) {
    first = std::clamp(first, 0, std::max(0, count - 10));
    if (selected < first) first = selected;
    if (selected >= first + 10) first = selected - 9;
}

void PanelState::moveGrid(int dx, int dy, int count, bool dock) {
    if (selected == dockRow) {
        if (dy < 0 && count > 0) selected = count - 1;
        return;
    }
    if (dock && dy > 0 && selected + 4 * dy >= count) {
        selected = dockRow;
        return;
    }
    const int index = selected + dy * 4 + dx;
    if (selected % 4 + dx < 0 || selected % 4 + dx > 3 || index < 0 || index >= count) return;
    selected = index;
}

}

