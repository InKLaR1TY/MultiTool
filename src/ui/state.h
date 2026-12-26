#pragma once

#include "geometry.h"

#include <optional>

namespace mt {

enum class MenuStyle { Radial, List, Grid };
enum class SelectionEffect { None, Run, Cancel, Activate, Recenter };

struct Selection {
    SelectionEffect effect = SelectionEffect::None;
    MenuPath path;
};

class RadialState {
public:
    RadialState(MenuNode root, RadialMetrics metrics, bool hold);
    RadialLayout layout() const;
    HitResult hit(PointF relative) const;
    void replace(MenuNode root, std::uint64_t now);
    bool settled(std::uint64_t now) const;
    Selection pointer(PointF relative, std::uint64_t now);
    Selection release(PointF relative, std::uint64_t now, bool seen = true);
    Selection select(HitResult hit);
    Selection digit(int number);
    Selection enter();
    void step(int direction);
    void back(bool levelOnly = false);
    bool disabled(const MenuPath& path) const;

    MenuNode tree;
    RadialMetrics metrics;
    MenuPath level, fan, focus;
    HitResult hover;
    bool hold;
    bool keyboard = false;
    std::optional<RectF> dock;

private:
    void open(const MenuPath& path, bool selectFirst);
    void focusRing();
    MenuPath openPath() const;
    void resetPointer();
    HitResult target_;
    std::uint64_t targetSince_ = 0;
    std::optional<std::uint64_t> fanSince_, levelSince_, contentSince_;
    bool leftCentre_ = true;
};

inline constexpr int dockRow = 1 << 20;

struct PanelState {
    int selected = 0, hovered = -1, first = 0;
    void moveList(int delta, int count, bool dock = false);
    void moveGrid(int dx, int dy, int count, bool dock = false);
    void makeVisible(int count);
};

}

