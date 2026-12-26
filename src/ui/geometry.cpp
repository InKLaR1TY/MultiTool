#include "geometry.h"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <numbers>

namespace mt {
namespace {

constexpr float radians = std::numbers::pi_v<float> / 180;

float normalize(float degrees) {
    degrees = std::fmod(degrees, 360.0f);
    return degrees < 0 ? degrees + 360 : degrees;
}

void paginateChildren(MenuNode& root, int limit, int childLimit) {
    if (root.children.size() > static_cast<std::size_t>(limit)) {
        auto first = root.children.begin() + limit - 1;
        MenuNode more;
        more.id = more.icon = "ui.more";
        more.titleKey = "palette.more";
        more.children.assign(std::make_move_iterator(first), std::make_move_iterator(root.children.end()));
        root.children.erase(first, root.children.end());
        root.children.push_back(std::move(more));
    }
    for (auto& child : root.children) {
        if (child.children.empty()) continue;
        paginateChildren(child, childLimit, limit);
    }
}

float fitAxis(float wanted, float half, float first, float last) {
    if (last - first <= 2 * half) return (first + last) / 2;
    return std::clamp(wanted, first + half, last - half);
}

}

MenuNode paginate(MenuNode root, int limit, int childLimit) {
    paginateChildren(root, std::max(2, limit), std::max(2, childLimit));
    return root;
}

const MenuNode* nodeAt(const MenuNode& root, const MenuPath& path) {
    auto node = &root;
    for (int index : path) {
        if (index < 0 || static_cast<std::size_t>(index) >= node->children.size()) return nullptr;
        node = &node->children[static_cast<std::size_t>(index)];
    }
    return node;
}

RadialLayout layoutRadial(const MenuNode& root, const RadialMetrics& metrics, const MenuPath& openPath) {
    RadialLayout result{metrics, {}, {}};
    MenuPath parentPath = openPath;
    int fanIndex = -1;
    if (openPath.size() % 2 != 0) {
        fanIndex = parentPath.back();
        parentPath.pop_back();
    }
    std::optional<MenuNode> pages;
    const MenuNode* parent = nodeAt(root, parentPath);
    if (!parent || parent->children.size() > static_cast<std::size_t>(metrics.maxPerRing) ||
        (fanIndex >= 0 && static_cast<std::size_t>(fanIndex) < parent->children.size() &&
         parent->children[static_cast<std::size_t>(fanIndex)].children.size() >
             static_cast<std::size_t>(std::min(8, metrics.maxPerRing)))) {
        pages = paginate(root, metrics.maxPerRing, std::min(8, metrics.maxPerRing));
        parent = nodeAt(*pages, parentPath);
    }
    if (!parent || parent->children.empty()) return result;
    const float sweep = 360.0f / static_cast<float>(parent->children.size());
    for (std::size_t i = 0; i < parent->children.size(); ++i) {
        auto path = parentPath;
        path.push_back(static_cast<int>(i));
        result.inner.push_back({std::move(path), sweep * (static_cast<float>(i) - 0.5f), sweep,
            metrics.innerRadius, metrics.innerEdge()});
    }
    if (fanIndex < 0 || static_cast<std::size_t>(fanIndex) >= result.inner.size()) return result;
    const auto& children = parent->children[static_cast<std::size_t>(fanIndex)].children;
    if (children.empty()) return result;
    const float count = static_cast<float>(children.size());
    const float step = std::clamp(200.0f / count, 32.0f, 44.0f);
    const float start = result.inner[static_cast<std::size_t>(fanIndex)].angle() - count * step / 2;
    for (std::size_t i = 0; i < children.size(); ++i) {
        auto path = openPath;
        path.push_back(static_cast<int>(i));
        result.fan.push_back({std::move(path), start + step * static_cast<float>(i), step,
            metrics.fanStart(), metrics.fanEnd()});
    }
    return result;
}

HitResult hitTest(const RadialLayout& layout, PointF point) {
    const float distance = std::hypot(point.x, point.y);
    if (distance < layout.metrics.innerRadius) return {{}, true};
    const float phi = std::atan2(point.x, -point.y) / radians;
    const auto offset = [phi](const Sector& sector) {
        const float turn = normalize(phi - sector.angle());
        return std::min(turn, 360 - turn);
    };
    if (distance >= layout.metrics.innerEdge() && !layout.fan.empty()) {
        const auto nearest = std::ranges::min_element(layout.fan, {}, offset);
        if (offset(*nearest) <= nearest->sweep / 2) return {nearest->path, false};
    }
    if (layout.inner.empty()) return {};
    return {std::ranges::min_element(layout.inner, {}, offset)->path, false};
}

HitResult shapeTest(const RadialLayout& layout, PointF point) {
    const float distance = std::hypot(point.x, point.y);
    if (distance > layout.metrics.fanEnd()) return {};
    auto hit = hitTest(layout, point);
    if (distance < layout.metrics.fanStart() || std::ranges::find(layout.fan, hit.path, &Sector::path) != layout.fan.end()) return hit;
    return {};
}

float fitScale(PointF size, PointF work, float scale) {
    return std::min({scale, work.x / size.x, work.y / size.y});
}

PointF polar(float radius, float angle) {
    return {radius * std::sin(angle * radians), -radius * std::cos(angle * radians)};
}

PointF fitCenter(PointF wanted, float outerRadius, RectF monitor) {
    return {fitAxis(wanted.x, outerRadius, monitor.left, monitor.right),
        fitAxis(wanted.y, outerRadius, monitor.top, monitor.bottom)};
}

RectF placePanel(PointF anchor, PointF size, RectF work, bool centered, bool morph) {
    const float half = size.y / 2;
    work = {work.left + 8, work.top + 8, work.right - 8, work.bottom - 8};
    float y = anchor.y;
    if (morph) y += half - 22;
    else if (!centered) y += anchor.y + 12 + size.y <= work.bottom ? 12 + half : -12 - half;
    const PointF point{fitAxis(anchor.x, size.x / 2, work.left, work.right), fitAxis(y, half, work.top, work.bottom)};
    return {point.x - size.x / 2, point.y - half, point.x + size.x / 2, point.y + half};
}

bool contains(RectF rect, PointF point) {
    return point.x >= rect.left && point.x < rect.right && point.y >= rect.top && point.y < rect.bottom;
}

}

