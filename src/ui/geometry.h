#pragma once

#include "shared/menu.h"

namespace mt {

struct PointF { float x = 0, y = 0; };
struct RectF { float left = 0, top = 0, right = 0, bottom = 0; };
using MenuPath = std::vector<int>;

inline const MenuPath dockPath{-1};

struct RadialMetrics {
    float innerRadius = 36, ringWidth = 86, outerRingWidth = 76;
    int maxPerRing = 8;
    bool labels = true, icons = true;
    float innerEdge() const { return innerRadius + ringWidth; }
    float fanStart() const { return innerEdge() + 4; }
    float fanEnd() const { return fanStart() + outerRingWidth; }
    float outerRadius() const { return fanEnd() + 8; }
};

struct Sector {
    MenuPath path;
    float start, sweep, inner, outer;
    float angle() const { return start + sweep / 2; }
};

struct RadialLayout {
    RadialMetrics metrics;
    std::vector<Sector> inner, fan;
};

struct HitResult {
    MenuPath path;
    bool centre = false;
    bool operator==(const HitResult&) const = default;
};

MenuNode paginate(MenuNode root, int limit, int childLimit);
const MenuNode* nodeAt(const MenuNode& root, const MenuPath& path);
RadialLayout layoutRadial(const MenuNode&, const RadialMetrics&, const MenuPath& openPath);
HitResult hitTest(const RadialLayout&, PointF);
HitResult shapeTest(const RadialLayout&, PointF);
PointF polar(float radius, float angle);
PointF fitCenter(PointF wanted, float outerRadius, RectF monitor);
float fitScale(PointF size, PointF work, float scale);
RectF placePanel(PointF anchor, PointF size, RectF work, bool centered, bool morph);
bool contains(RectF rect, PointF point);

}

