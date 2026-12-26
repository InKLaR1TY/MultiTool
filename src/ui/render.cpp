#include "render.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace mt {
namespace {

constexpr TextStyle caption{11, 14};
constexpr TextStyle compact{12, 16};
constexpr TextStyle body{14, 20};
constexpr TextStyle strong{14, 20, true};
constexpr TextStyle search{15, 20};
constexpr TextStyle answer{18, 24, true};
constexpr TextStyle mono{13, 20, false, true};
constexpr TextStyle format{13, 16, true};

TextStyle center(TextStyle style, int lines = 1) {
    style.align = DWRITE_TEXT_ALIGNMENT_CENTER;
    style.lines = lines;
    return style;
}

float smallRadius(const Theme& theme) { return std::round(theme.radius * 0.4f); }
float controlRadius(const Theme& theme) { return std::round(theme.radius / 2); }
float frameRadius(const Theme& theme) { return std::max(0.0f, theme.radius - 2); }

void line(Canvas& canvas, RectF rect, uint32_t color) {
    canvas.border(rect, color);
}

void frame(Canvas& canvas, PointF size, const Theme& theme) {
    const RectF box{0, 0, size.x, size.y};
    if (canvas.nativeFrame) {
        canvas.fill(box, theme.surface);
        return;
    }
    canvas.fill(box, theme.surface, frameRadius(theme));
    canvas.border(box, theme.border, frameRadius(theme));
}

float listHeight(const Theme& theme) {
    return std::round(std::max(34.0f, 14 + 20 * theme.fontSize / 14) * theme.density);
}

float tileHeight(const Theme& theme) { return std::round(84 * theme.density); }

bool overlap(RectF a, RectF b) {
    return a.left < b.right && b.left < a.right && a.top < b.bottom && b.top < a.bottom;
}

struct ItemBlock {
    PointF center;
    float width = 0, icon = 0, gap = 0, text = 0;
    float top() const { return center.y - (icon + gap + text) / 2; }
    RectF label() const {
        const float y = top() + icon + gap;
        return {center.x - width / 2, y, center.x + width / 2, y + text};
    }
};

bool fits(const ItemBlock& block, const Sector& sector) {
    constexpr float pad = 2;
    constexpr float radians = std::numbers::pi_v<float> / 180;
    const auto box = block.label();
    const float nearX = std::clamp(0.0f, box.left, box.right), nearY = std::clamp(0.0f, box.top, box.bottom);
    if (std::hypot(nearX, nearY) < sector.inner + pad) return false;
    const PointF first{std::cos(sector.start * radians), std::sin(sector.start * radians)};
    const float end = (sector.start + sector.sweep) * radians;
    const PointF last{std::cos(end), std::sin(end)};
    for (const float x : {box.left, box.right}) {
        for (const float y : {box.top, box.bottom}) {
            if (std::hypot(x, y) > sector.outer - pad) return false;
            if (sector.sweep <= 180 && (x * first.x + y * first.y < pad || x * last.x + y * last.y > -pad)) return false;
        }
    }
    return true;
}

ItemBlock placeItem(Canvas& canvas, const Sector& sector, std::wstring_view title, const TextStyle& type,
    float icon, bool label) {
    const float middle = (sector.inner + sector.outer) / 2;
    const float base = sector.sweep < 52 && sector.inner < 100 ? 6.0f : 0.0f;
    ItemBlock block{polar(middle + base, sector.angle()), 0, icon, 0, 0};
    if (!label) return block;
    const float natural = canvas.measure(title, type).x + 2;
    const float limit = std::min(natural, sector.outer - sector.inner - 5);
    const float least = std::min(limit, 38.0f);
    const auto widest = [&](int lines) {
        ItemBlock best = block;
        for (const float shift : {0.0f, 3.0f, -3.0f, 6.0f, -6.0f}) {
            auto candidate = block;
            candidate.gap = icon > 0 ? 2.0f : 0.0f;
            candidate.center = polar(middle + base + shift, sector.angle());
            candidate.text = type.line * static_cast<float>(lines);
            for (candidate.width = limit; candidate.width >= least && candidate.width > best.width; candidate.width -= 1) {
                if (!fits(candidate, sector)) continue;
                best = candidate;
                break;
            }
            if (best.width >= limit) break;
        }
        return best;
    };
    const auto single = widest(1);
    if (single.width >= natural || type.lines == 1) return single;
    const auto wrapped = widest(type.lines);
    if (wrapped.width == 0) return single;
    return canvas.measure(title, type, wrapped.width).y > type.line * 1.5f ? wrapped : single;
}

struct PlacedItem {
    ItemBlock block;
    TextStyle type;
    float icon = 0;
    bool label = false;
};

PlacedItem placeRadial(Canvas& canvas, const RadialMetrics& metrics, const Sector& sector, const DisplayItem& item, bool fan) {
    PlacedItem result;
    const bool wanted = metrics.labels || item.format;
    const bool icon = metrics.icons && !(fan && item.format);
    result.icon = icon ? (!wanted ? 24.0f : fan ? 16.0f : 20.0f) : 0;
    result.type = item.format && fan ? format : !icon ? compact : caption;
    if (fan && !item.format) result.type.line = 13;
    result.type.align = DWRITE_TEXT_ALIGNMENT_CENTER;
    result.type.lines = item.format && fan ? 1 : 2;
    result.block = placeItem(canvas, sector, item.title, result.type, result.icon, wanted);
    result.label = result.block.width > 0;
    if (!result.label) result.block.icon = result.icon = 24;
    return result;
}

void radialItem(Canvas& canvas, const Theme& base, PointF centerPoint, const Sector& sector,
    const RadialState& state, const DisplayItem& item, bool fan, bool hot, bool open, float offset) {
    const bool disabled = !item.disabled.empty();
    hot = hot && !disabled;
    const auto theme = activeTheme(base, hot || open);
    Sector drawn = sector;
    drawn.inner += offset;
    drawn.outer += offset;
    const auto placed = placeRadial(canvas, state.metrics, drawn, item, fan);
    const auto fill = open ? theme.surfaceSelected : hot ? theme.surfaceHover : theme.surface;
    canvas.sector(centerPoint, drawn, fill);
    if (hot || open) {
        drawn.inner = drawn.outer - 3;
        canvas.sector(centerPoint, drawn, accentMark(theme, fill));
    } else if (item.submenu && !fan) {
        const float radius = drawn.outer - 5;
        const float sweep = 12 / radius * 180 / std::numbers::pi_v<float>;
        canvas.arc(centerPoint, radius, sector.angle() - sweep / 2, sweep, theme.textMuted, 2);
    }
    const uint32_t color = disabled ? theme.textDisabled : hot && item.danger ? theme.danger : theme.text;
    auto block = placed.block;
    const float size = placed.icon;
    const float used = placed.label ? std::min(block.width, canvas.measure(item.title, placed.type, block.width).x) : 0.0f;
    block.center = {block.center.x + centerPoint.x, block.center.y + centerPoint.y};
    const auto label = block.label();
    if (size > 0) canvas.icon(item.icon, {block.center.x - size / 2, block.top()}, size, color);
    if (placed.label) canvas.text(item.title, label, placed.type, color);
    if (fan || state.hold || sector.path.back() >= 8) return;
    const auto pDigit = polar(state.metrics.innerRadius + 8, sector.angle());
    const PointF digit{centerPoint.x + pDigit.x, centerPoint.y + pDigit.y};
    const RectF badge{digit.x - 6, digit.y - 7, digit.x + 6, digit.y + 7};
    const RectF iconBox{block.center.x - size / 2, block.top(), block.center.x + size / 2, block.top() + size};
    const RectF textBox{block.center.x - used / 2, label.top, block.center.x + used / 2, label.bottom};
    if ((!placed.label || !overlap(badge, textBox)) && (size == 0 || !overlap(badge, iconBox))) {
        canvas.text(std::to_wstring(sector.path.back() + 1), badge, mt::center(caption), theme.textMuted);
    }
}

void drawContext(Canvas& canvas, const Theme& theme, const PanelView& view, PointF size, bool grid) {
    const float y = grid ? 0.0f : 44.0f;
    const float height = grid ? 32.0f : 28.0f;
    const float x = grid ? 12.0f : 14.0f;
    if (view.breadcrumb) canvas.icon("ui.back", {x, y + (height - 14) / 2}, 14, theme.textMuted);
    canvas.text(view.context, {x + (view.breadcrumb ? 20 : 0), y, size.x - x, y + height}, compact, theme.textMuted);
}

void drawButton(Canvas& canvas, const Theme& theme, RectF rect, std::wstring_view title, bool primary, bool hot) {
    const auto color = primary ? (hot ? theme.accentFillHover : theme.accentFill) :
        hot ? theme.surfaceHover : theme.surface;
    canvas.fill(rect, color, controlRadius(theme));
    if (!primary) canvas.border(rect, theme.borderControl, controlRadius(theme));
    else if (hot && theme.accentFillHover == theme.accentFill) {
        canvas.border({rect.left + 2, rect.top + 2, rect.right - 2, rect.bottom - 2}, theme.onAccent, controlRadius(theme));
    }
    canvas.text(title, rect, center(body), primary ? theme.onAccent : activeTheme(theme, hot).text);
}

void drawDock(Canvas& canvas, const Theme& base, RectF box, const DisplayItem& item, bool selected, bool hot) {
    const auto theme = activeTheme(base, selected || hot);
    const auto fill = selected ? base.surfaceSelected : hot ? base.surfaceHover : base.surface;
    canvas.fill(box, fill, controlRadius(base));
    canvas.border(box, selected || hot ? accentMark(theme, fill) : base.borderControl, controlRadius(base));
    const float y = (box.top + box.bottom) / 2;
    const float text = canvas.measure(item.title, compact).x + 2;
    const float width = 16 + 6 + text;
    if (box.right - box.left < width + 12) {
        canvas.icon(item.icon, {(box.left + box.right) / 2 - 8, y - 8}, 16, theme.text);
        return;
    }
    const float x = (box.left + box.right - width) / 2;
    canvas.icon(item.icon, {x, y - 8}, 16, theme.text);
    canvas.text(item.title, {x + 22, box.top, x + width, box.bottom}, compact, theme.text);
}

void drawRoundDock(Canvas& canvas, const Theme& base, RectF box, const DisplayItem& item, bool label, bool hot) {
    const auto theme = activeTheme(base, hot);
    const PointF middle{(box.left + box.right) / 2, (box.top + box.bottom) / 2};
    const float radius = (box.right - box.left) / 2;
    const auto fill = hot ? base.surfaceHover : base.surface;
    canvas.disc(middle, radius - 1, fill, hot ? accentMark(theme, fill) : base.border);
    const float half = canvas.measure(item.title, caption).x / 2 + 1;
    if (!label || std::hypot(half, 11.0f) > radius - 2) {
        canvas.icon(item.icon, {middle.x - 10, middle.y - 10}, 20, theme.text);
        return;
    }
    canvas.icon(item.icon, {middle.x - 9, middle.y - 20}, 18, theme.text);
    canvas.text(item.title, {middle.x - half, middle.y - 1, middle.x + half, middle.y + 13}, center(caption), theme.text);
}

void focusFrame(Canvas& canvas, const Theme& theme, RectF rect) {
    for (const float grow : {1.0f, 2.0f}) {
        canvas.border({rect.left - grow, rect.top - grow, rect.right + grow, rect.bottom + grow}, theme.accentFg, controlRadius(theme) + grow);
    }
}

double luminance(uint32_t rgb) {
    const auto linear = [rgb](int shift) {
        const double channel = ((rgb >> shift) & 255) / 255.0;
        return channel <= 0.04045 ? channel / 12.92 : std::pow((channel + 0.055) / 1.055, 2.4);
    };
    return 0.2126 * linear(16) + 0.7152 * linear(8) + 0.0722 * linear(0);
}

}

int PanelView::count() const { return static_cast<int>(rows.size()) + (answer ? 1 : 0); }

double contrastRatio(uint32_t first, uint32_t second) {
    const double a = luminance(first) + 0.05, b = luminance(second) + 0.05;
    return std::max(a, b) / std::min(a, b);
}

uint32_t accentMark(const Theme& theme, uint32_t fill) {
    constexpr double visible = 3;
    return contrastRatio(theme.accentFill, theme.surface) >= visible && contrastRatio(theme.accentFill, fill) >= visible ?
        theme.accentFill : theme.accentFg;
}

Theme activeTheme(Theme theme, bool active) {
    if (active && theme.surfaceHover == theme.accentFill) {
        theme.text = theme.textMuted = theme.textDisabled = theme.accentFg = theme.danger = theme.border = theme.accentFill = theme.onAccent;
    }
    return theme;
}

std::vector<RadialLabel> radialLabels(Canvas& canvas, const RadialState& state, const ItemView& display) {
    std::vector<RadialLabel> result;
    const auto layout = state.layout();
    for (const auto* ring : {&layout.inner, &layout.fan}) {
        for (const auto& sector : *ring) {
            const auto item = display(*nodeAt(state.tree, sector.path));
            const auto placed = placeRadial(canvas, state.metrics, sector, item, ring == &layout.fan);
            result.push_back({sector.path, placed.block.label(), placed.label,
                placed.label && canvas.complete(item.title, placed.type, placed.block.width)});
        }
    }
    return result;
}

PointF radialSize(const RadialMetrics& metrics) {
    const auto diameter = 2 * metrics.outerRadius();
    return {diameter, diameter + 64};
}

RectF radialDock(const RadialMetrics& metrics) {
    constexpr float diagonal = std::numbers::sqrt2_v<float>, lift = 6;
    const float right = metrics.outerRadius(), bottom = right - lift;
    const float room = (diagonal * right - lift / diagonal - metrics.fanEnd() - 2) / (1 + diagonal);
    const float size = 2 * std::min(34.0f, room);
    return {right - size, bottom - size, right, bottom};
}

RectF panelDock(MenuStyle style, PointF size) {
    if (style == MenuStyle::Grid) return {8, size.y - 38, size.x - 8, size.y - 8};
    return {size.x - 126, size.y - 33, size.x - 8, size.y - 5};
}

PointF panelSize(MenuStyle style, const PanelView& view, const Theme& theme) {
    const float dock = !view.dock ? 0.0f : style == MenuStyle::Grid ? 38.0f : 10.0f;
    if (style == MenuStyle::Grid) {
        const int rows = std::max(1, (view.count() + 3) / 4);
        return {412, dock + 48 + static_cast<float>(rows) * tileHeight(theme) + static_cast<float>(rows - 1) * 4};
    }
    if (view.count() == 0) return {520, dock + 156};
    const bool answerVisible = view.answer && view.state.first == 0;
    const int visible = std::min(10, view.count() - view.state.first);
    return {520, dock + 108 + static_cast<float>(visible - (answerVisible ? 1 : 0)) * listHeight(theme) +
        (answerVisible ? 52.0f : 0.0f)};
}

PointF panelLimit(MenuStyle style, const Theme& theme) {
    if (style == MenuStyle::Grid) return {412, 94 + 3 * tileHeight(theme)};
    return {520, 118 + std::max(52.0f, listHeight(theme)) + 9 * listHeight(theme)};
}

RectF panelRow(MenuStyle style, const PanelView& view, const Theme& theme, int index) {
    if (style == MenuStyle::Grid) {
        const float y = 40 + static_cast<float>(index / 4) * (tileHeight(theme) + 4);
        const float x = 8 + static_cast<float>(index % 4) * 100;
        return {x, y, x + 96, y + tileHeight(theme)};
    }
    const float row = listHeight(theme);
    if (view.answer && index == 0) return {8, 76, 512, 128};
    const float shift = view.answer && view.state.first == 0 ? 52 - row : 0;
    const float y = 76 + static_cast<float>(index - view.state.first) * row + shift;
    return {8, y, 512, y + row};
}

int panelHit(MenuStyle style, const PanelView& view, const Theme& theme, PointF point) {
    const int first = style == MenuStyle::Grid ? 0 : view.state.first;
    const int last = style == MenuStyle::Grid ? view.count() : std::min(first + 10, view.count());
    for (int i = first; i < last; ++i) {
        if (contains(panelRow(style, view, theme, i), point)) return i;
    }
    if (view.dock && contains(panelDock(style, panelSize(style, view, theme)), point)) return dockRow;
    return -1;
}

void drawRadial(Canvas& canvas, const Theme& theme, const RadialState& state, const RadialView& view,
    const ItemView& display) {
    const auto size = radialSize(state.metrics);
    const PointF middle{size.x / 2, size.y / 2};
    const auto layout = state.layout();
    const auto hit = state.keyboard ? HitResult{state.focus, false} : state.hover;
    const auto itemAt = [&](const MenuPath& path) {
        if (path == dockPath && view.dock) return *view.dock;
        const auto* item = nodeAt(state.tree, path);
        return item ? display(*item) : DisplayItem{};
    };
    for (const auto& sector : layout.inner) {
        radialItem(canvas, theme, middle, sector, state, itemAt(sector.path), false,
            hit.path == sector.path, state.fan == sector.path, 0);
    }
    if (!layout.inner.empty()) canvas.arc(middle, state.metrics.innerEdge(), 0, 360, theme.border);
    const auto& fan = view.closingFan && view.previousFan ? view.previousFan->fan : layout.fan;
    if (!fan.empty()) {
        canvas.opacity(view.fanOpacity);
        for (const auto& sector : fan) {
            radialItem(canvas, theme, middle, sector, state, itemAt(sector.path), true,
                hit.path == sector.path, false, view.fanOffset);
        }
        const float start = fan.front().start;
        const float sweep = fan.back().start + fan.back().sweep - start;
        canvas.arc(middle, state.metrics.fanStart() + view.fanOffset, start, sweep, theme.border);
        canvas.arc(middle, state.metrics.fanEnd() + view.fanOffset, start, sweep, theme.border);
        canvas.opacity(1);
    }
    if (state.dock && view.dock) {
        const auto& box = *state.dock;
        drawRoundDock(canvas, theme, {middle.x + box.left, middle.y + box.top, middle.x + box.right, middle.y + box.bottom},
            *view.dock, state.metrics.labels, hit.path == dockPath);
    }
    const auto centreTheme = activeTheme(theme, hit.centre);
    canvas.disc(middle, state.metrics.innerRadius - 4, hit.centre ? theme.surfaceHover : theme.surface, theme.border);
    canvas.icon(view.paused ? "app.pause" : state.level.empty() ? "ui.cancel" : "ui.back",
        {middle.x - 8, middle.y - 8}, 16, view.paused && !hit.centre ? theme.warning : hit.centre ? centreTheme.text : theme.textMuted);
    const bool waiting = !view.loading.empty() && hit.path.empty();
    if (!hit.centre && hit.path.empty() && !waiting) return;
    const auto item = waiting ? DisplayItem{} : itemAt(hit.path);
    std::wstring label = waiting ? view.loading : hit.centre ? (state.level.empty() ? view.cancel : view.back) : item.title;
    if (!state.hold && hit.path.size() == state.level.size() + 2 && hit.path.back() < 8) {
        label = std::to_wstring(hit.path.back() + 1) + L"  " + label;
    }
    const auto suffix = !item.disabled.empty() ? L" · " + item.disabled :
        !item.hotkey.empty() ? L"   " + item.hotkey : std::wstring{};
    const auto breadcrumb = waiting ? std::wstring{} : view.breadcrumb;
    const auto value = breadcrumb + label + suffix;
    const float network = item.network ? 20.0f : 0.0f;
    const float width = std::min({360.0f, size.x, canvas.measure(value, compact).x + 22 + network});
    const float y = view.captionAbove ? 12.0f : size.y - 36;
    const RectF box{middle.x - width / 2, y, middle.x + width / 2, y + 24};
    canvas.fill(box, theme.surface, smallRadius(theme));
    canvas.border(box, theme.border, smallRadius(theme));
    if (item.network) canvas.icon("ui.network", {box.right - 24, y + 5}, 14, theme.textMuted);
    canvas.text(value, {box.left + 10, y, box.right - 10 - network, y + 24}, compact,
        item.danger ? theme.danger : waiting ? theme.textMuted : theme.text,
        {{0, static_cast<unsigned>(breadcrumb.size()), theme.textMuted},
         {static_cast<unsigned>(breadcrumb.size() + label.size()), static_cast<unsigned>(suffix.size()), theme.textMuted}});
}

void drawPanel(Canvas& canvas, const Theme& theme, MenuStyle style, const PanelView& view) {
    const auto size = panelSize(style, view, theme);
    frame(canvas, size, theme);
    const bool grid = style == MenuStyle::Grid;
    if (view.dock) drawDock(canvas, theme, panelDock(style, size), *view.dock,
        !view.hold && view.state.selected == dockRow, view.state.hovered == dockRow);
    if (grid || !view.hold) drawContext(canvas, theme, view, size, grid);
    if (grid) {
        line(canvas, {0, 31, size.x, 32}, theme.border);
        for (int i = 0; i < view.count(); ++i) {
            auto box = panelRow(style, view, theme, i);
            const auto& row = view.rows[static_cast<std::size_t>(i)];
            const bool selected = !view.hold && i == view.state.selected;
            const bool hot = i == view.state.hovered && row.disabled.empty();
            const auto local = activeTheme(theme, selected || hot);
            if (selected || hot) canvas.fill(box, selected ? theme.surfaceSelected : theme.surfaceHover, controlRadius(theme));
            const auto color = row.disabled.empty() ? local.text : local.textDisabled;
            if (selected) canvas.fill({box.left + 12, box.bottom - 3, box.right - 12, box.bottom - 1}, accentMark(local, theme.surfaceSelected), 1);
            canvas.icon(row.icon, {box.left + 36, box.top + 16}, 24, color);
            canvas.text(row.title, {box.left + 6, box.top + 46, box.right - 6, std::min(box.bottom - 3, box.top + 78)},
                center(compact, 2), color);
            if (i < 9 && !view.hold) canvas.text(std::to_wstring(i + 1),
                {box.left + 6, box.top + 4, box.left + 22, box.top + 18}, caption, local.textMuted);
            if (row.submenu) canvas.icon("ui.chevron_right", {box.right - 18, box.bottom - 18}, 12, local.textMuted);
        }
        if (view.state.hovered >= 0 && view.state.hovered < view.count()) {
            const auto& reason = view.rows[static_cast<std::size_t>(view.state.hovered)].disabled;
            if (!reason.empty()) {
                canvas.fill({8, 1, size.x - 8, 31}, theme.surface);
                canvas.text(reason, {12, 0, size.x - 12, 32}, compact, theme.textMuted);
            }
        }
        return;
    }
    if (view.hold) {
        canvas.text(view.context, {14, 0, size.x - 14, 71}, body, theme.textMuted);
        line(canvas, {0, 71, size.x, 72}, theme.border);
    } else {
        canvas.icon("ui.search", {14, 14}, 16, theme.textMuted);
        if (!view.liveEdit) canvas.text(view.query.empty() ? view.placeholder : view.query,
            {40, 0, size.x - 14, 44}, search, view.query.empty() ? theme.textMuted : theme.text);
        line(canvas, {0, 43, size.x, 44}, theme.border);
    }
    const float footer = size.y - (view.dock ? 38 : 28);
    line(canvas, {0, footer, size.x, footer + 1}, theme.border);
    canvas.text(view.hold ? view.release : view.footer, {14, footer, view.dock ? panelDock(style, size).left - 8 : size.x - 14, size.y}, compact, theme.textMuted);
    if (view.count() == 0) {
        canvas.text(view.empty, {8, 76, size.x - 8, footer}, center(body), theme.textMuted);
        return;
    }
    const int last = std::min(view.count(), view.state.first + 10);
    for (int i = view.state.first; i < last; ++i) {
        const auto box = panelRow(style, view, theme, i);
        const bool selected = !view.hold && i == view.state.selected;
        const bool answered = i == 0 && view.answer;
        const bool hovered = i == view.state.hovered && (answered ||
            view.rows[static_cast<std::size_t>(i - (view.answer ? 1 : 0))].disabled.empty());
        const auto local = activeTheme(theme, selected || (hovered && !answered));
        if (answered) {
            const auto& entry = *view.answer;
            if (selected) canvas.fill(box, theme.surfaceSelected, smallRadius(theme));
            canvas.fill({box.left, box.top + 7, box.left + 2, box.bottom - 7}, accentMark(local, selected ? theme.surfaceSelected : theme.surface), 1);
            canvas.text(entry.expression, {box.left + 12, box.top + 3, box.right - 150, box.top + 22}, compact, local.textMuted);
            canvas.text(entry.value, {box.left + 12, box.top + 21, box.right - 150, box.bottom - 3},
                answer, entry.error ? local.danger : local.text);
            auto hint = compact;
            hint.align = DWRITE_TEXT_ALIGNMENT_TRAILING;
            canvas.text(entry.hint, {box.right - 150, box.top, box.right - 8, box.bottom}, hint, local.textMuted);
            continue;
        }
        const auto& row = view.rows[static_cast<std::size_t>(i - (view.answer ? 1 : 0))];
        if (selected || hovered) canvas.fill(box, selected ? theme.surfaceSelected : theme.surfaceHover, smallRadius(theme));
        if (selected) canvas.fill({box.left, box.top + 7, box.left + 2, box.bottom - 7}, accentMark(local, selected ? theme.surfaceSelected : theme.surface), 1);
        const auto color = row.disabled.empty() ? (hovered && row.danger ? local.danger : local.text) : local.textDisabled;
        const float y = (box.top + box.bottom) / 2;
        float trailing = box.right - 8;
        canvas.icon(row.icon, {box.left + 8, y - 8}, 16, color);
        if (row.submenu) {
            trailing -= 14;
            canvas.icon("ui.chevron_right", {trailing, y - 7}, 14, local.textMuted);
            trailing -= 6;
        }
        if (row.network) {
            trailing -= 14;
            canvas.icon("ui.network", {trailing, y - 7}, 14, local.textMuted);
            trailing -= 6;
        }
        if (!row.hotkey.empty()) {
            const float width = canvas.measure(row.hotkey, compact).x + 2;
            canvas.text(row.hotkey, {trailing - width, box.top, trailing, box.bottom}, compact, local.textMuted);
            trailing -= width + 8;
        } else if (i - view.state.first < 9 && !view.hold) {
            const RectF badge{trailing - 18, y - 9, trailing, y + 9};
            canvas.border(badge, local.border, theme.radius == 0 ? 0.0f : 3.0f);
            canvas.text(std::to_wstring(i - view.state.first + 1), badge, center(caption), local.textMuted);
            trailing -= 26;
        }
        const float x = box.left + 36;
        const auto& secondary = row.disabled.empty() ? row.secondary : row.disabled;
        const float reserve = secondary.empty() ? 0 : std::min(148.0f, canvas.measure(secondary, compact).x + 8);
        const float end = std::min(trailing - reserve, x + canvas.measure(row.title, body).x + 3);
        std::vector<TextMark> marks;
        for (auto match : row.emphasis) marks.push_back({match, 1, local.accentFg, true});
        canvas.text(row.title, {x, box.top, end, box.bottom}, body, color, marks);
        canvas.text(secondary, {end + 8, box.top, trailing, box.bottom}, compact, local.textMuted);
    }
    if (view.count() > 10 && view.showScroll) {
        const float height = footer - 80;
        const float thumb = height * 10 / static_cast<float>(view.count());
        const float y = 76 + (height - thumb) * static_cast<float>(view.state.first) / static_cast<float>(view.count() - 10);
        canvas.fill({514, y, 518, y + thumb}, theme.borderControl, theme.radius == 0 ? 0.0f : 2.0f);
    }
}

PointF askSize() { return {420, 176}; }
RectF askField() { return {14, 82, askSize().x - 14, 116}; }

RectF askButton(int id) {
    const auto size = askSize();
    if (id == 1) return {size.x - 34, 6, size.x - 6, 34};
    const float right = size.x - 14 - (id == 3 ? 134.0f : 0.0f);
    return {right - (id == 3 ? 110.0f : 126.0f), size.y - 42, right, size.y - 10};
}

void drawAsk(Canvas& canvas, const Theme& theme, const AskView& view) {
    const auto size = askSize();
    frame(canvas, size, theme);
    canvas.icon(view.action.icon, {14, 12}, 16, theme.text);
    canvas.text(view.action.title, {38, 0, 190, 40}, strong, theme.text);
    auto right = compact;
    right.align = DWRITE_TEXT_ALIGNMENT_TRAILING;
    canvas.text(view.files, {194, 0, size.x - 44, 40}, right, theme.textMuted);
    if (view.hovered == 1) canvas.fill(askButton(1), theme.surfaceHover, smallRadius(theme));
    canvas.icon("ui.close", {size.x - 28, 12}, 16, activeTheme(theme, view.hovered == 1).textMuted);
    canvas.text(view.label, {14, 52, size.x - 14, 74}, body, theme.text);
    canvas.fill(askField(), theme.field, controlRadius(theme));
    canvas.border(askField(), theme.borderControl, controlRadius(theme));
    if (!view.live) canvas.text(view.value.empty() ? view.hint : view.value, {24, 82, size.x - 24, 116}, body, view.value.empty() ? theme.textMuted : theme.text);
    drawButton(canvas, theme, askButton(3), view.cancel, false, view.hovered == 3);
    drawButton(canvas, theme, askButton(2), view.run, true, view.hovered == 2);
    if (view.focused) focusFrame(canvas, theme, askButton(view.focused));
}

PointF resultSize(Canvas& canvas, ResultView& view) {
    auto wrapped = compact;
    wrapped.lines = 4;
    view.noticeHeight = view.notice.empty() ? 0.0f : std::max(28.0f, 12 + canvas.measure(view.notice, wrapped, 412).y);
    if (view.manual) return {460, 420};
    const auto type = view.error ? body : mono;
    auto multiline = type;
    multiline.lines = 14;
    const auto bodyHeight = view.counts.empty() ?
        std::clamp(canvas.measure(view.body, multiline, 412).y, 40.0f, 280.0f) + 16 :
        static_cast<float>(view.counts.size()) * 24;
    const float detail = view.details.empty() ? 0.0f : view.detailOpen ? 108.0f : 28.0f;
    return {460, std::clamp(92 + bodyHeight + view.noticeHeight + detail, 160.0f, 560.0f)};
}

RectF resultBody(const ResultView& view, PointF size) {
    const float end = size.y - 52 - (view.details.empty() ? 0.0f : view.detailOpen ? 108.0f : 28.0f);
    return {14, view.manual ? 218.0f : 40 + view.noticeHeight, size.x - 14, end};
}

RectF resultPicker(const ResultView& view, PointF size) {
    return {14, 180, view.hasParameter ? 226.0f : size.x - 14, 212};
}

RectF resultParameter(PointF size) { return {234, 180, size.x - 14, 212}; }

RectF resultDetails(const ResultView& view, PointF size) {
    const float top = resultBody(view, size).bottom + 28;
    return {14, top, size.x - 14, top + 76};
}

RectF resultButton(const ResultView& view, PointF size, int id) {
    if (id == 5) return resultPicker(view, size);
    const float bottom = size.y - 10;
    if (id == 1) return {size.x - 34, 6, size.x - 6, 34};
    if (id == 2) return {size.x - (view.error ? 100.0f : view.manual ? 192.0f : 130.0f), bottom - 32, size.x - 14, bottom};
    if (id == 3) return {size.x - (view.error ? 242.0f : view.manual ? 286.0f : 224.0f), bottom - 32,
        size.x - (view.error ? 108.0f : view.manual ? 200.0f : 138.0f), bottom};
    auto area = resultBody(view, size);
    return {area.left, area.bottom, area.left + 130, area.bottom + 28};
}

void drawResult(Canvas& canvas, const Theme& theme, const ResultView& view, PointF size) {
    frame(canvas, size, theme);
    canvas.icon(view.error ? "ui.error" : view.action.icon, {14, 12}, 16, view.error ? theme.danger : theme.text);
    canvas.text(view.action.title, {38, 0, size.x - 42, 40}, strong, theme.text);
    if (view.hovered == 1) canvas.fill(resultButton(view, size, 1), theme.surfaceHover, smallRadius(theme));
    canvas.icon("ui.close", {size.x - 28, 12}, 16, activeTheme(theme, view.hovered == 1).textMuted);
    if (!view.notice.empty()) {
        auto wrapped = compact;
        wrapped.lines = 4;
        canvas.icon("ui.warning", {14, 47}, 14, theme.warning);
        canvas.text(view.notice, {34, 46, size.x - 14, 34 + view.noticeHeight}, wrapped, theme.textMuted);
    }
    if (view.manual) {
        canvas.fill({14, 40, size.x - 14, 174}, theme.field, controlRadius(theme));
        canvas.border({14, 40, size.x - 14, 174}, theme.borderControl, controlRadius(theme));
        const auto picker = resultPicker(view, size);
        canvas.fill(picker, theme.field, controlRadius(theme));
        canvas.border(picker, theme.borderControl, controlRadius(theme));
        canvas.text(view.picker, {picker.left + 10, picker.top, picker.right - 52, picker.bottom}, body, theme.text);
        auto key = compact;
        key.align = DWRITE_TEXT_ALIGNMENT_TRAILING;
        canvas.text(L"F4", {picker.right - 50, picker.top, picker.right - 28, picker.bottom}, key, theme.textMuted);
        canvas.icon("ui.chevron_down", {picker.right - 24, 188}, 16, theme.textMuted);
        if (view.hasParameter) {
            const auto parameter = resultParameter(size);
            canvas.fill(parameter, theme.field, controlRadius(theme));
            canvas.border(parameter, theme.borderControl, controlRadius(theme));
            if (!view.liveEdit) canvas.text(view.parameter, {244, 180, size.x - 24, 212}, body, theme.textMuted);
        }
        if (!view.liveEdit) canvas.text(view.input, {24, 44, size.x - 24, 76}, mono, theme.textMuted);
    }
    const auto box = resultBody(view, size);
    if (!view.counts.empty()) {
        float y = box.top;
        for (const auto& [label, value] : view.counts) {
            auto right = body;
            right.align = DWRITE_TEXT_ALIGNMENT_TRAILING;
            canvas.text(label, {14, y, 156, y + 24}, body, theme.textMuted);
            canvas.text(value, {156, y, 214, y + 24}, right, theme.text);
            y += 24;
        }
    } else {
        if (!view.error) {
            canvas.fill(box, theme.field, controlRadius(theme));
            canvas.border(box, theme.border, controlRadius(theme));
        }
        if (!view.liveEdit || view.error) {
            auto type = view.error ? body : mono;
            type.lines = 14;
            const float x = box.left + (view.error ? 0 : 10);
            const float width = box.right - x - 10;
            const float textHeight = std::min(box.bottom - box.top - 8, canvas.measure(view.body, type, width).y);
            canvas.text(view.body, {x, box.top + 6, x + width, box.top + 6 + textHeight}, type, theme.text);
        }
    }
    if (!view.details.empty()) {
        canvas.text(view.detailsLabel, resultButton(view, size, 4), compact, theme.accentFg);
        if (view.detailOpen && !view.liveEdit) {
            auto code = mono;
            code.size = 12;
            code.lines = 4;
            const float height = std::min(76.0f, canvas.measure(view.details, code, size.x - 28).y);
            canvas.text(view.details, {14, box.bottom + 28, size.x - 14, box.bottom + 28 + height}, code, theme.text);
        }
    }
    if (view.error) {
        if (view.hasLog) drawButton(canvas, theme, resultButton(view, size, 3), view.logLabel, false, view.hovered == 3);
        drawButton(canvas, theme, resultButton(view, size, 2), view.close, true, view.hovered == 2);
    } else {
        drawButton(canvas, theme, resultButton(view, size, 3), view.close, false, view.hovered == 3);
        drawButton(canvas, theme, resultButton(view, size, 2), view.copy, true, view.hovered == 2);
    }
    if (view.focused) focusFrame(canvas, theme, resultButton(view, size, view.focused));
}

namespace {

constexpr float toastText = 380;

TextStyle toastStyle(const ToastView& view) {
    auto style = body;
    if (view.preview.empty()) style.lines = 4;
    return style;
}

}

PointF toastSize(Canvas& canvas, const ToastView& view) {
    const auto style = toastStyle(view);
    const auto title = canvas.measure(view.title, style, view.preview.empty() ? toastText : 4000);
    if (view.preview.empty()) return {50 + title.x, 12 + title.y};
    return {std::min(640.0f, 48 + title.x + canvas.measure(view.preview, body).x), 32};
}

void drawToast(Canvas& canvas, const Theme& theme, PointF size, const ToastView& view) {
    const RectF box{0, 0, size.x, size.y};
    canvas.fill(box, theme.surface, controlRadius(theme));
    canvas.border(box, theme.border, controlRadius(theme));
    if (view.kind == ToastKind::Progress) {
        canvas.arc({20, 16}, 6, view.turn, 270, accentMark(theme, theme.surface), 2);
    } else {
        const bool good = view.kind == ToastKind::Success, warning = view.kind == ToastKind::Warning;
        canvas.icon(good ? "ui.check" : warning ? "ui.warning" : "ui.error", {12, 8}, 16,
            good ? theme.success : warning ? theme.warning : theme.danger);
    }
    if (view.preview.empty()) {
        canvas.text(view.title, {36, 6, size.x - 12, size.y - 6}, toastStyle(view), theme.text);
        return;
    }
    const float end = 36 + canvas.measure(view.title, body).x + 2;
    canvas.text(view.title, {36, 0, end, 32}, body, theme.text);
    canvas.text(view.preview, {end + 8, 0, size.x - 12, 32}, body, theme.textMuted);
}

Theme contrastTheme(Theme theme, const ContrastColors& colors) {
    theme.background = theme.surface = theme.field = colors.window;
    theme.text = theme.textMuted = theme.accentFg = theme.danger = theme.warning = theme.success = colors.text;
    theme.border = theme.borderControl = colors.text;
    theme.textDisabled = colors.disabled;
    theme.accentFill = theme.accentFillHover = theme.accentFillPressed = colors.highlight;
    theme.surfaceHover = theme.surfaceSelected = colors.highlight;
    theme.onAccent = colors.highlightText;
    return theme;
}

Theme systemContrast(Theme theme) {
    HIGHCONTRASTW high{sizeof(HIGHCONTRASTW), 0, nullptr};
    if (!SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(high), &high, 0) || !(high.dwFlags & HCF_HIGHCONTRASTON)) {
        return theme;
    }
    const auto color = [](int index) {
        const auto value = GetSysColor(index);
        return static_cast<uint32_t>((GetRValue(value) << 16) | (GetGValue(value) << 8) | GetBValue(value));
    };
    return contrastTheme(theme, {color(COLOR_WINDOW), color(COLOR_WINDOWTEXT), color(COLOR_GRAYTEXT),
        color(COLOR_HIGHLIGHT), color(COLOR_HIGHLIGHTTEXT)});
}

}

