#include "shapes.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace mt::screen {
namespace {

float toSegment(D2D1_POINT_2F point, D2D1_POINT_2F a, D2D1_POINT_2F b) {
    const float dx = b.x - a.x, dy = b.y - a.y, length = dx * dx + dy * dy;
    const float t = length > 0 ? std::clamp(((point.x - a.x) * dx + (point.y - a.y) * dy) / length, 0.f, 1.f) : 0;
    return std::hypot(point.x - a.x - t * dx, point.y - a.y - t * dy);
}

}

D2D1_RECT_F bounds(const Shape& shape) {
    if (shape.points.empty()) return {};
    D2D1_RECT_F box{shape.points[0].x, shape.points[0].y, shape.points[0].x, shape.points[0].y};
    for (const auto point : shape.points) {
        box.left = std::min(box.left, point.x);
        box.top = std::min(box.top, point.y);
        box.right = std::max(box.right, point.x);
        box.bottom = std::max(box.bottom, point.y);
    }
    if (shape.tool == Tool::Number) {
        const float radius = 8 + shape.width * 2;
        box = {box.left - radius, box.top - radius, box.right + radius, box.bottom + radius};
    }
    return box;
}

bool hits(const Shape& shape, D2D1_POINT_2F point, float slack) {
    const auto box = bounds(shape);
    const bool inside = point.x >= box.left - slack && point.x <= box.right + slack && point.y >= box.top - slack && point.y <= box.bottom + slack;
    if (!inside) return false;
    const float reach = slack + shape.width / 2;
    switch (shape.tool) {
    case Tool::Arrow:
    case Tool::Line:
    case Tool::Pen:
    case Tool::Marker:
        for (std::size_t i = 1; i < shape.points.size(); ++i) if (toSegment(point, shape.points[i - 1], shape.points[i]) <= reach) return true;
        return false;
    case Tool::Box:
        return point.x <= box.left + reach || point.x >= box.right - reach || point.y <= box.top + reach || point.y >= box.bottom - reach;
    case Tool::Ellipse: {
        const float rx = std::max(1.f, (box.right - box.left) / 2), ry = std::max(1.f, (box.bottom - box.top) / 2);
        const float x = (point.x - box.left - rx) / rx, y = (point.y - box.top - ry) / ry;
        return std::abs(std::hypot(x, y) - 1) * std::min(rx, ry) <= reach;
    }
    default: return true;
    }
}

void move(Shape& shape, float dx, float dy) {
    for (auto& point : shape.points) {
        point.x += dx;
        point.y += dy;
    }
}

bool meaningful(const Shape& shape) {
    if (shape.points.empty()) return false;
    if (shape.tool == Tool::Text) return shape.text.find_first_not_of(L" \r\n\t") != std::wstring::npos;
    if (shape.tool == Tool::Number) return true;
    const auto box = bounds(shape);
    if (shape.tool == Tool::Blur) return box.right - box.left >= 3 && box.bottom - box.top >= 3;
    return shape.points.size() > 1 && std::max(box.right - box.left, box.bottom - box.top) >= 3;
}

D2D1_POINT_2F straighten(D2D1_POINT_2F from, D2D1_POINT_2F to, bool box) {
    const float dx = to.x - from.x, dy = to.y - from.y;
    if (box) {
        const float side = std::max(std::abs(dx), std::abs(dy));
        return {from.x + std::copysign(side, dx), from.y + std::copysign(side, dy)};
    }
    constexpr float step = std::numbers::pi_v<float> / 4;
    const float angle = std::round(std::atan2(dy, dx) / step) * step, length = std::hypot(dx, dy);
    return {from.x + std::cos(angle) * length, from.y + std::sin(angle) * length};
}

void Drawing::remember() {
    past_.push_back(shapes_);
    if (past_.size() > 200) past_.erase(past_.begin());
    future_.clear();
}

void Drawing::add(Shape shape) {
    remember();
    shapes_.push_back(std::move(shape));
}

void Drawing::replace(std::size_t index, Shape shape) {
    if (index >= shapes_.size()) return;
    remember();
    shapes_[index] = std::move(shape);
}

void Drawing::remove(std::size_t index) {
    if (index >= shapes_.size()) return;
    remember();
    shapes_.erase(shapes_.begin() + static_cast<std::ptrdiff_t>(index));
}

void Drawing::clear() {
    if (shapes_.empty()) return;
    remember();
    shapes_.clear();
}

bool Drawing::undo() {
    if (past_.empty()) return false;
    future_.push_back(std::move(shapes_));
    shapes_ = std::move(past_.back());
    past_.pop_back();
    return true;
}

bool Drawing::redo() {
    if (future_.empty()) return false;
    past_.push_back(std::move(shapes_));
    shapes_ = std::move(future_.back());
    future_.pop_back();
    return true;
}

int Drawing::nextNumber() const {
    int last = 0;
    for (const auto& shape : shapes_) if (shape.tool == Tool::Number) last = std::max(last, shape.number);
    return last + 1;
}

std::optional<std::size_t> Drawing::hit(D2D1_POINT_2F point, float slack) const {
    for (std::size_t i = shapes_.size(); i--;) if (hits(shapes_[i], point, slack)) return i;
    return std::nullopt;
}

}
