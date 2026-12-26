#include "view.h"

#include "color.h"
#include "shared/i18n.h"
#include "shared/strings.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <format>

namespace mt::screen {
namespace {

constexpr std::array<std::uint32_t, 7> swatches{0xE5484D, 0xF5A524, 0x30A46C, 0x0091FF, 0x7C4DFF, 0x111111, 0xFFFFFF};
constexpr std::array<float, 3> widths{2, 4, 8};

struct ToolKey { std::string_view id; Tool tool; int key; wchar_t letter; };
constexpr std::array<ToolKey, 10> tools{{{"screen.tool.select", Tool::Select, 'V', L'V'}, {"screen.tool.arrow", Tool::Arrow, 'A', L'A'},
    {"screen.tool.line", Tool::Line, 'L', L'L'}, {"screen.tool.box", Tool::Box, 'R', L'R'}, {"screen.tool.ellipse", Tool::Ellipse, 'O', L'O'},
    {"screen.tool.pen", Tool::Pen, 'P', L'P'}, {"screen.tool.marker", Tool::Marker, 'M', L'M'}, {"screen.tool.text", Tool::Text, 'T', L'T'},
    {"screen.tool.number", Tool::Number, 'N', L'N'}, {"screen.tool.blur", Tool::Blur, 'B', L'B'}}};
constexpr std::array<std::pair<std::string_view, std::string_view>, 7> commands{{{"screen.undo", "Ctrl+Z"}, {"screen.redo", "Ctrl+Y"},
    {"screen.do.text", "Ctrl+T"}, {"screen.do.pin", "Ctrl+P"}, {"screen.do.save", "Ctrl+S"}, {"ui.copy", "Enter"}, {"ui.close", "Esc"}}};

std::wstring label(std::string_view key) { return utf8ToWide(tr(key)).value_or(L""); }
D2D1_POINT_2F spot(POINT point) { return {static_cast<float>(point.x), static_cast<float>(point.y)}; }
D2D1_RECT_F rectOf(RECT area) { return D2D1::RectF(static_cast<float>(area.left), static_cast<float>(area.top), static_cast<float>(area.right), static_cast<float>(area.bottom)); }
bool inside(D2D1_RECT_F area, POINT point) { return point.x >= area.left && point.x < area.right && point.y >= area.top && point.y < area.bottom; }
bool hollow(RECT area) { return area.right <= area.left || area.bottom <= area.top; }

RECT between(POINT a, POINT b) { return {std::min(a.x, b.x), std::min(a.y, b.y), std::max(a.x, b.x) + 1, std::max(a.y, b.y) + 1}; }

bool alike(std::uint32_t a, std::uint32_t b) {
    for (const int shift : {0, 8, 16}) if (std::abs(static_cast<int>((a >> shift) & 255) - static_cast<int>((b >> shift) & 255)) > 14) return false;
    return true;
}

bool samePlace(const Shape& a, const Shape& b) {
    if (a.width != b.width || a.points.size() != b.points.size()) return false;
    for (std::size_t i = 0; i < a.points.size(); ++i) if (a.points[i].x != b.points[i].x || a.points[i].y != b.points[i].y) return false;
    return true;
}

}

std::optional<Mode> modeOf(std::string_view action) {
    constexpr std::array<std::pair<std::string_view, Mode>, 11> modes{{{"screen.region", Mode::Region}, {"screen.window", Mode::Window},
        {"screen.full", Mode::Full}, {"screen.text", Mode::Text}, {"screen.code", Mode::Code}, {"screen.color", Mode::Color}, {"screen.ruler", Mode::Ruler},
        {"screen.lens", Mode::Lens}, {"screen.scroll", Mode::Scroll}, {"screen.record", Mode::Record}, {"screen.pin", Mode::Pin}}};
    const auto found = std::ranges::find(modes, action, &std::pair<std::string_view, Mode>::first);
    return found == modes.end() ? std::nullopt : std::optional(found->second);
}

View::View(Image shot, std::vector<Target> targets, std::vector<Monitor> monitors, ViewOptions options)
    : shot_(std::move(shot)), targets_(std::move(targets)), monitors_(std::move(monitors)), options_(std::move(options)), pointer_(options_.pointer) {
    if (monitors_.empty()) monitors_.push_back({{0, 0, shot_.width, shot_.height}, 1});
    if (options_.mode == Mode::Full) beginEdit(clip(monitor(pointer_).area, shot_));
    if (options_.mode == Mode::Ruler) measureAround();
}

const Monitor& View::monitor(POINT point) const {
    const auto found = std::ranges::find_if(monitors_, [&](const Monitor& value) { return PtInRect(&value.area, point) != FALSE; });
    return found == monitors_.end() ? monitors_.front() : *found;
}

float View::scale() const {
    const POINT middle{(selection_.left + selection_.right) / 2, (selection_.top + selection_.bottom) / 2};
    return monitor(editing_ ? middle : pointer_).scale;
}

std::uint32_t View::colorAt(POINT point) const {
    if (shot_.empty()) return 0;
    return shot_.at(std::clamp<int>(point.x, 0, shot_.width - 1), std::clamp<int>(point.y, 0, shot_.height - 1)) & 0xFFFFFF;
}

Image View::picture() const {
    auto shapes = drawing_.shapes();
    if (typing_ && meaningful(current_)) shapes.push_back(current_);
    return render(shot_, selection_, shapes, {});
}

void View::beginEdit(RECT area) {
    selection_ = area;
    editing_ = true;
    drag_ = Drag::None;
}

void View::choose(RECT area) {
    area = clip(area, shot_);
    if (hollow(area)) return;
    selection_ = area;
    switch (options_.mode) {
    case Mode::Text: finish(Outcome::Text); break;
    case Mode::Code: finish(Outcome::Code); break;
    case Mode::Scroll: finish(Outcome::Scroll); break;
    case Mode::Record: finish(Outcome::Record); break;
    case Mode::Pin: finish(Outcome::Pin); break;
    default: beginEdit(area); break;
    }
}

void View::targetLost() {
    if (drag_ == Drag::None) return;
    if (drag_ == Drag::Select || drag_ == Drag::Resize || drag_ == Drag::Move) selection_ = saved_;
    drag_ = Drag::None;
}

void View::release() {
    bitmap_.Reset();
    blurred_.clear();
}

std::vector<D2D1_POINT_2F> View::handles() const {
    const auto area = rectOf(selection_);
    const float x = (area.left + area.right) / 2, y = (area.top + area.bottom) / 2;
    return {{area.left, area.top}, {x, area.top}, {area.right, area.top}, {area.right, y}, {area.right, area.bottom}, {x, area.bottom}, {area.left, area.bottom}, {area.left, y}};
}

int View::handleAt(POINT point) const {
    if (!editing_) return -1;
    const auto places = handles();
    const float reach = 8 * scale();
    for (int i = 0; i < 8; ++i) if (std::abs(places[i].x - point.x) <= reach && std::abs(places[i].y - point.y) <= reach) return i;
    return -1;
}

std::vector<Button> View::buttons() const {
    std::vector<Button> result;
    if (!editing_) return result;
    const float unit = scale(), cell = 34 * unit, pad = 5 * unit, gap = 9 * unit;
    const POINT middle{(selection_.left + selection_.right) / 2, (selection_.top + selection_.bottom) / 2};
    const auto screen = rectOf(clip(monitor(middle).area, shot_));
    const auto chosen = rectOf(selection_);
    const float length = cell * (tools.size() + commands.size()) + gap * 2 + pad * 2, height = cell + pad * 2;
    const bool styled = tool_ != Tool::Select || chosen_;
    const float both = styled ? height * 2 + 6 * unit : height;
    float left = std::clamp(chosen.right - length, screen.left + 8 * unit, std::max(screen.left + 8 * unit, screen.right - length - 8 * unit));
    float top = chosen.bottom + 10 * unit;
    if (top + both > screen.bottom - 4 * unit) top = chosen.top - both - 10 * unit;
    if (top < screen.top + 4 * unit) top = std::min(chosen.bottom, screen.bottom) - both - 14 * unit;
    left = std::round(left);
    top = std::round(top);
    result.push_back({"bar", {left, top, left + length, top + height}});
    float x = left + pad;
    const auto put = [&](std::string_view id, float y) {
        result.push_back({std::string(id), {x, y, x + cell, y + cell}});
        x += cell;
    };
    for (const auto& tool : tools) put(tool.id, top + pad);
    x += gap;
    for (std::size_t i = 0; i < commands.size(); ++i) {
        if (i == 2) x += gap;
        put(commands[i].first, top + pad);
    }
    if (styled) {
        const float row = top + height + 6 * unit;
        const float size = cell * (swatches.size() + widths.size()) + gap + pad * 2;
        result.push_back({"bar", {left, row, left + size, row + height}});
        x = left + pad;
        for (std::size_t i = 0; i < swatches.size(); ++i) put("color." + std::to_string(i), row + pad);
        x += gap;
        for (std::size_t i = 0; i < widths.size(); ++i) put("width." + std::to_string(i), row + pad);
    }
    return result;
}

std::string View::buttonAt(POINT point) const {
    std::string found;
    for (const auto& button : buttons()) if (inside(button.area, point)) found = button.id;
    return found;
}

void View::press(std::string_view id) {
    if (id == "bar" || id.empty()) return;
    const auto recolor = [&](const auto& change) {
        if (typing_) change(current_);
        else if (chosen_ && *chosen_ < drawing_.shapes().size()) {
            auto shape = drawing_.shapes()[*chosen_];
            change(shape);
            drawing_.replace(*chosen_, std::move(shape));
        }
    };
    if (id.starts_with("color.")) {
        color_ = swatches[static_cast<std::size_t>(id.back() - '0')];
        recolor([&](Shape& shape) { shape.color = color_; });
        return;
    }
    if (id.starts_with("width.")) {
        width_ = widths[static_cast<std::size_t>(id.back() - '0')];
        recolor([&](Shape& shape) {
            shape.width = width_ * scale();
            if (shape.tool != Tool::Text || shape.points.size() < 2) return;
            const auto extent = Painter().measure(shape.text, textSize(shape), true);
            shape.points[1] = {shape.points[0].x + extent.width, shape.points[0].y + extent.height};
        });
        return;
    }
    if (const auto tool = std::ranges::find(tools, id, &ToolKey::id); tool != tools.end()) {
        endText();
        tool_ = tool->tool;
        chosen_.reset();
        return;
    }
    endText();
    if (id == "screen.undo") { drawing_.undo(); chosen_.reset(); }
    else if (id == "screen.redo") { drawing_.redo(); chosen_.reset(); }
    else if (id == "screen.do.text") finish(Outcome::Text);
    else if (id == "screen.do.pin") finish(Outcome::Pin);
    else if (id == "screen.do.save") finish(Outcome::Save);
    else if (id == "ui.copy") finish(Outcome::Copy);
    else if (id == "ui.close") finish(Outcome::Cancel);
}

void View::endText() {
    if (!typing_) return;
    typing_ = false;
    if (meaningful(current_)) {
        Painter painter;
        const auto extent = painter.measure(current_.text, textSize(current_), true);
        current_.points.resize(1);
        current_.points.push_back({current_.points[0].x + extent.width, current_.points[0].y + extent.height});
        drawing_.add(current_);
    }
    current_ = {};
}

void View::down(POINT point, bool shift) {
    pointer_ = point;
    start_ = grabbed_ = point;
    if (options_.mode == Mode::Lens) return finish(Outcome::Cancel);
    if (options_.mode == Mode::Color) {
        palette_.push_back(colorAt(point));
        if (shift) return;
        text_.clear();
        for (const auto color : palette_) text_ += (text_.empty() ? "" : "\r\n") + colorText(color, options_.colorFormat);
        return finish(Outcome::Color);
    }
    if (options_.mode == Mode::Ruler) {
        drag_ = Drag::Measure;
        measured_ = false;
        return;
    }
    if (!editing_) {
        saved_ = selection_ = {};
        drag_ = Drag::Select;
        return;
    }
    if (const auto button = buttonAt(point); !button.empty()) return press(button);
    if (typing_) {
        endText();
        if (tool_ != Tool::Text) return;
    }
    saved_ = selection_;
    if (tool_ == Tool::Select) {
        if (const int handle = handleAt(point); handle >= 0) {
            handle_ = handle;
            drag_ = Drag::Resize;
        } else if (const auto hit = drawing_.hit(spot(point), 5 * scale())) {
            chosen_ = hit;
            current_ = drawing_.shapes()[*hit];
            color_ = current_.color;
            drag_ = Drag::Shape;
        } else if (PtInRect(&selection_, point)) {
            chosen_.reset();
            drag_ = Drag::Move;
        } else {
            chosen_.reset();
            if (drawing_.shapes().empty() && options_.mode != Mode::Full) {
                editing_ = false;
                saved_ = selection_ = {};
                drag_ = Drag::Select;
            }
        }
        return;
    }
    if (!PtInRect(&selection_, point)) return;
    current_ = {tool_, {spot(point)}, color_, width_ * scale(), {}, 0};
    if (tool_ == Tool::Text) {
        typing_ = true;
        return;
    }
    if (tool_ == Tool::Number) {
        current_.number = drawing_.nextNumber();
        drawing_.add(current_);
        return;
    }
    if (tool_ != Tool::Pen && tool_ != Tool::Marker) current_.points.push_back(spot(point));
    drag_ = Drag::Draw;
}

void View::motion(POINT point, bool shift) {
    pointer_ = point;
    straight_ = shift;
    switch (drag_) {
    case Drag::Select:
        if (options_.mode != Mode::Window && (std::abs(point.x - start_.x) > 3 || std::abs(point.y - start_.y) > 3 || !hollow(selection_)))
            selection_ = clip(between(start_, point), shot_);
        break;
    case Drag::Move: {
        const LONG width = saved_.right - saved_.left, height = saved_.bottom - saved_.top;
        const LONG left = std::clamp<LONG>(saved_.left + point.x - start_.x, 0, shot_.width - width);
        const LONG top = std::clamp<LONG>(saved_.top + point.y - start_.y, 0, shot_.height - height);
        selection_ = {left, top, left + width, top + height};
        break;
    }
    case Drag::Resize: {
        auto area = saved_;
        const LONG dx = point.x - start_.x, dy = point.y - start_.y;
        if (handle_ == 0 || handle_ == 6 || handle_ == 7) area.left += dx;
        if (handle_ >= 2 && handle_ <= 4) area.right += dx;
        if (handle_ <= 2) area.top += dy;
        if (handle_ >= 4 && handle_ <= 6) area.bottom += dy;
        area = clip(area, shot_);
        if (!hollow(area)) selection_ = area;
        break;
    }
    case Drag::Draw: {
        auto to = spot(point);
        if (tool_ == Tool::Pen || tool_ == Tool::Marker) {
            if (shift) current_.points.resize(1);
            const auto last = current_.points.back();
            if (shift || std::hypot(to.x - last.x, to.y - last.y) >= 1.5f)
                current_.points.push_back(shift ? straighten(current_.points.front(), to, false) : to);
        } else {
            if (shift && tool_ != Tool::Blur) to = straighten(current_.points[0], to, tool_ == Tool::Box || tool_ == Tool::Ellipse);
            current_.points.back() = to;
        }
        break;
    }
    case Drag::Shape:
        mt::screen::move(current_, static_cast<float>(point.x - grabbed_.x), static_cast<float>(point.y - grabbed_.y));
        grabbed_ = point;
        break;
    default:
        hovered_ = editing_ ? buttonAt(point) : "";
        if (options_.mode == Mode::Ruler && drag_ == Drag::None) measureAround();
        break;
    }
}

void View::up(POINT point, bool shift) {
    motion(point, shift);
    const auto drag = std::exchange(drag_, Drag::None);
    switch (drag) {
    case Drag::Select:
        if (!hollow(selection_) && selection_.right - selection_.left > 2 && selection_.bottom - selection_.top > 2) choose(selection_);
        else {
            selection_ = {};
            if (const auto* target = targetAt(targets_, point)) choose(target->area);
            else choose(monitor(point).area);
        }
        break;
    case Drag::Draw:
        if (meaningful(current_)) drawing_.add(current_);
        current_ = {};
        break;
    case Drag::Shape:
        if (chosen_ && (point.x != start_.x || point.y != start_.y)) drawing_.replace(*chosen_, current_);
        current_ = {};
        break;
    case Drag::Measure: {
        const LONG dx = std::abs(point.x - start_.x), dy = std::abs(point.y - start_.y);
        if (dx < 3 && dy < 3) {
            text_ = std::format("{} × {}", around_.right - around_.left, around_.bottom - around_.top);
            finish(Outcome::Measure);
        } else {
            POINT end = point;
            if (shift) {
                const auto straight = straighten(spot(start_), spot(point), false);
                end = {std::lround(straight.x), std::lround(straight.y)};
            }
            lines_.push_back({start_, end});
            measured_ = true;
        }
        break;
    }
    default: break;
    }
}

bool View::doubleClick(POINT point) {
    const bool accepted = editing_ && tool_ == Tool::Select && buttonAt(point).empty() && PtInRect(&selection_, point);
    if (accepted) finish(Outcome::Copy);
    return accepted;
}

void View::wheel(int steps) {
    if (options_.mode == Mode::Lens) zoom_ = std::clamp(zoom_ * std::pow(1.25f, static_cast<float>(steps)), 1.f, 16.f);
    else if (options_.mode == Mode::Color) {
        const auto place = std::ranges::find(colorFormats, options_.colorFormat) - colorFormats.begin();
        const auto count = static_cast<std::ptrdiff_t>(colorFormats.size());
        options_.colorFormat = colorFormats[static_cast<std::size_t>(((place - steps) % count + count) % count)];
    } else if (editing_ && tool_ != Tool::Select) {
        const auto place = std::ranges::find(widths, width_) - widths.begin();
        press("width." + std::to_string(std::clamp<std::ptrdiff_t>(place + (steps > 0 ? 1 : -1), 0, 2)));
    }
}

void View::key(int code, bool shift, bool control) {
    if (typing_) {
        if (code == VK_ESCAPE) {
            typing_ = false;
            current_ = {};
        } else if (code == VK_RETURN && !shift) endText();
        else if (code == VK_RETURN) current_.text += L'\n';
        else if (code == VK_BACK && !current_.text.empty()) {
            if (current_.text.size() > 1 && IS_LOW_SURROGATE(current_.text.back())) current_.text.pop_back();
            current_.text.pop_back();
        }
        return;
    }
    if (code == VK_ESCAPE) {
        if (drag_ != Drag::None) {
            targetLost();
            current_ = {};
        } else if (editing_ && tool_ != Tool::Select) tool_ = Tool::Select;
        else finish(Outcome::Cancel);
        return;
    }
    if (options_.mode == Mode::Color && code == VK_TAB) return wheel(shift ? 1 : -1);
    if (options_.mode == Mode::Lens && (code == VK_ADD || code == VK_OEM_PLUS)) return wheel(1);
    if (options_.mode == Mode::Lens && (code == VK_SUBTRACT || code == VK_OEM_MINUS)) return wheel(-1);
    if (options_.mode == Mode::Ruler) {
        if (code == VK_DELETE || code == VK_BACK) lines_.clear();
        if (control && code == 'C' && !lines_.empty()) {
            const auto [from, to] = lines_.back();
            text_ = std::format("{} × {}", std::abs(to.x - from.x) + 1, std::abs(to.y - from.y) + 1);
            finish(Outcome::Measure);
        }
        return;
    }
    if (!editing_) {
        if (code == VK_RETURN && options_.mode == Mode::Color) down(pointer_, shift);
        else if (code == VK_RETURN && options_.mode != Mode::Lens) choose(monitor(pointer_).area);
        return;
    }
    if (control) {
        if (code == 'C') press("ui.copy");
        else if (code == 'S') finish(shift ? Outcome::SaveAs : Outcome::Save);
        else if (code == 'Z') press(shift ? "screen.redo" : "screen.undo");
        else if (code == 'Y') press("screen.redo");
        else if (code == 'T') press("screen.do.text");
        else if (code == 'P') press("screen.do.pin");
        else if (code == 'A') selection_ = {0, 0, shot_.width, shot_.height};
        return;
    }
    if (code == VK_RETURN) return press("ui.copy");
    if (code == VK_DELETE && chosen_) {
        drawing_.remove(*chosen_);
        chosen_.reset();
        return;
    }
    const LONG dx = code == VK_LEFT ? -1 : code == VK_RIGHT ? 1 : 0, dy = code == VK_UP ? -1 : code == VK_DOWN ? 1 : 0;
    if (dx || dy) {
        auto area = selection_;
        area.right += dx;
        area.bottom += dy;
        if (!shift) {
            area.left += dx;
            area.top += dy;
        }
        if (!hollow(area) && area.left >= 0 && area.top >= 0 && area.right <= shot_.width && area.bottom <= shot_.height) selection_ = area;
        return;
    }
    if (const auto tool = std::ranges::find(tools, code, &ToolKey::key); tool != tools.end()) press(tool->id);
}

void View::character(wchar_t value) {
    if (typing_ && value >= 32 && value != 127 && current_.text.size() < 2000) current_.text += value;
}

void View::paste(std::wstring_view text) {
    if (!typing_) return;
    for (const auto ch : text.substr(0, 2000)) if (ch == L'\n' || ch >= 32) current_.text += ch;
}

Pointer View::pointer() const {
    if (options_.mode == Mode::Lens || !editing_) return Pointer::Cross;
    if (!buttonAt(pointer_).empty()) return Pointer::Hand;
    if (tool_ == Tool::Text) return Pointer::Text;
    if (tool_ != Tool::Select) return Pointer::Cross;
    const int handle = drag_ == Drag::Resize ? handle_ : handleAt(pointer_);
    if (handle >= 0) return std::array{Pointer::Falling, Pointer::Vertical, Pointer::Rising, Pointer::Horizontal}[handle % 4];
    return PtInRect(&selection_, pointer_) || drag_ == Drag::Shape ? Pointer::Move : Pointer::Arrow;
}

void View::measureAround() {
    if (shot_.empty()) return;
    const int x = std::clamp<int>(pointer_.x, 0, shot_.width - 1), y = std::clamp<int>(pointer_.y, 0, shot_.height - 1);
    const auto color = shot_.at(x, y);
    int left = x, right = x, top = y, bottom = y;
    while (left > 0 && alike(shot_.at(left - 1, y), color)) --left;
    while (right + 1 < shot_.width && alike(shot_.at(right + 1, y), color)) ++right;
    while (top > 0 && alike(shot_.at(x, top - 1), color)) --top;
    while (bottom + 1 < shot_.height && alike(shot_.at(x, bottom + 1), color)) ++bottom;
    around_ = {left, top, right + 1, bottom + 1};
}

void View::drawShade(Painter& painter, RECT area) const {
    const auto whole = D2D1::RectF(0, 0, static_cast<float>(shot_.width), static_cast<float>(shot_.height));
    const auto hole = rectOf(area);
    constexpr float strength = 0.45f;
    painter.fill({0, 0, whole.right, hole.top}, 0, strength);
    painter.fill({0, hole.bottom, whole.right, whole.bottom}, 0, strength);
    painter.fill({0, hole.top, hole.left, hole.bottom}, 0, strength);
    painter.fill({hole.right, hole.top, whole.right, hole.bottom}, 0, strength);
}

void View::drawLabel(Painter& painter, std::wstring_view value, D2D1_POINT_2F place, bool centered, const POINT* home) const {
    const float unit = scale(), size = 13 * unit, height = 26 * unit;
    const float width = painter.measure(value, size).width + 18 * unit;
    const auto screen = rectOf(clip(monitor(home ? *home : pointer_).area, shot_));
    if (centered) place.x -= width / 2;
    place.x = std::round(std::clamp(place.x, screen.left + 4, std::max(screen.left + 4, screen.right - width - 4)));
    place.y = std::round(std::clamp(place.y, screen.top + 4, std::max(screen.top + 4, screen.bottom - height - 4)));
    const D2D1_RECT_F box{place.x, place.y, place.x + width, place.y + height};
    painter.fill(box, options_.theme.surface, 1, 5 * unit);
    painter.frame(box, options_.theme.border, 1, 5 * unit);
    painter.text(value, box, size, options_.theme.text, true);
}

void View::drawLoupe(Painter& painter) {
    const float unit = scale();
    const int cells = 15, half = cells / 2;
    const float cell = std::round(9 * unit), side = cells * cell;
    const bool picker = options_.mode == Mode::Color;
    const float row = 22 * unit, caption = (picker ? row * (colorFormats.size() + (palette_.empty() ? 0 : 1)) : row * 2) + 12 * unit;
    const auto screen = rectOf(clip(monitor(pointer_).area, shot_));
    float left = pointer_.x + 22 * unit, top = pointer_.y + 22 * unit;
    const float width = std::max(side, (picker ? 214 : 150) * unit);
    if (left + width > screen.right - 4) left = pointer_.x - 22 * unit - width;
    if (top + side + caption > screen.bottom - 4) top = pointer_.y - 22 * unit - side - caption;
    left = std::round(std::max(left, screen.left + 4));
    top = std::round(std::max(top, screen.top + 4));
    const D2D1_RECT_F box{left, top, left + width, top + side + caption};
    painter.fill(box, options_.theme.surface);
    const float inset = std::round((width - side) / 2);
    for (int y = 0; y < cells; ++y) for (int x = 0; x < cells; ++x) {
        const POINT at{pointer_.x - half + x, pointer_.y - half + y};
        const bool real = at.x >= 0 && at.y >= 0 && at.x < shot_.width && at.y < shot_.height;
        const float cx = left + inset + x * cell, cy = top + y * cell;
        painter.fill({cx, cy, cx + cell, cy + cell}, real ? colorAt(at) : options_.theme.background);
    }
    const float mx = left + inset + half * cell, my = top + half * cell;
    painter.frame({mx - 2, my - 2, mx + cell + 2, my + cell + 2}, 0xFFFFFF, 1);
    painter.frame({mx - 1, my - 1, mx + cell + 1, my + cell + 1}, 0x000000, 1);
    painter.frame(box, options_.theme.border, 1);
    float y = top + side + 6 * unit;
    const auto line = [&](std::wstring_view value, bool strong) {
        const D2D1_RECT_F area{left + 10 * unit, y, box.right - 10 * unit, y + row};
        if (strong) painter.fill({left + 4 * unit, y, box.right - 4 * unit, y + row}, options_.theme.surfaceSelected, 1, 4 * unit);
        painter.text(value, area, 13 * unit, strong ? options_.theme.text : options_.theme.textMuted);
        y += row;
    };
    const auto color = colorAt(pointer_);
    if (picker) {
        for (const auto format : colorFormats) line(utf8ToWide(colorText(color, format)).value_or(L""), format == options_.colorFormat);
        for (std::size_t i = 0; i < palette_.size() && i < 9; ++i) {
            const float cx = left + 10 * unit + i * 21 * unit;
            painter.fill({cx, y + 3 * unit, cx + 16 * unit, y + 19 * unit}, palette_[i], 1, 3 * unit);
            painter.frame({cx, y + 3 * unit, cx + 16 * unit, y + 19 * unit}, options_.theme.border, 1, 3 * unit);
        }
    } else {
        line(utf8ToWide(colorText(color, "hex")).value_or(L""), false);
        line(std::format(L"{}, {}", pointer_.x, pointer_.y), false);
    }
}

void View::drawBars(Painter& painter) const {
    const float unit = scale();
    const auto& theme = options_.theme;
    for (const auto& [id, area] : buttons()) {
        if (id == "bar") {
            painter.fill(area, theme.surface, 1, 8 * unit);
            painter.frame(area, theme.border, 1, 8 * unit);
            continue;
        }
        const auto tool = std::ranges::find(tools, id, &ToolKey::id);
        const bool active = tool != tools.end() && tool->tool == tool_;
        const D2D1_RECT_F cell{area.left + unit, area.top + unit, area.right - unit, area.bottom - unit};
        if (active) painter.fill(cell, theme.accentFill, 1, 5 * unit);
        else if (id == hovered_) painter.fill(cell, theme.surfaceHover, 1, 5 * unit);
        const float cx = (area.left + area.right) / 2, cy = (area.top + area.bottom) / 2;
        if (id.starts_with("color.")) {
            const auto color = swatches[static_cast<std::size_t>(id.back() - '0')];
            painter.target()->FillEllipse({{cx, cy}, 8 * unit, 8 * unit}, painter.brush(color));
            painter.target()->DrawEllipse({{cx, cy}, 8 * unit, 8 * unit}, painter.brush(theme.borderControl), 1);
            if (color == color_) painter.target()->DrawEllipse({{cx, cy}, 12 * unit, 12 * unit}, painter.brush(theme.text), 1.5f * unit);
            continue;
        }
        if (id.starts_with("width.")) {
            const float value = widths[static_cast<std::size_t>(id.back() - '0')];
            if (value == width_) painter.fill(cell, theme.surfaceSelected, 1, 5 * unit);
            painter.line({cx - 8 * unit, cy}, {cx + 8 * unit, cy}, theme.text, value * unit * 0.75f);
            continue;
        }
        const bool off = (id == "screen.undo" && !drawing_.canUndo()) || (id == "screen.redo" && !drawing_.canRedo());
        const float size = 20 * unit;
        painter.icon(id, {cx - size / 2, cy - size / 2}, size, off ? theme.textDisabled : active ? theme.onAccent : theme.text);
    }
    if (hovered_.empty() || hovered_ == "bar") return;
    std::wstring title;
    if (const auto tool = std::ranges::find(tools, hovered_, &ToolKey::id); tool != tools.end()) title = label(tool->id) + L"  " + tool->letter;
    else if (const auto command = std::ranges::find(commands, hovered_, &std::pair<std::string_view, std::string_view>::first); command != commands.end())
        title = label(hovered_ == "ui.copy" ? "screen.do.copy" : hovered_ == "ui.close" ? "screen.do.close" : hovered_) + L"  " + utf8ToWide(command->second).value_or(L"");
    if (title.empty()) return;
    const auto all = buttons();
    const auto button = std::ranges::find(all, hovered_, &Button::id);
    if (button == all.end()) return;
    const auto bar = all.front().area;
    const float above = bar.top - 32 * unit;
    drawLabel(painter, title, {(button->area.left + button->area.right) / 2, above > 4 ? above : bar.bottom + 6 * unit}, true);
}

void View::drawRuler(Painter& painter) {
    const float unit = scale();
    const auto measure = [&](POINT from, POINT to) {
        const auto a = spot(from), b = spot(to);
        painter.line({a.x + .5f, a.y + .5f}, {b.x + .5f, b.y + .5f}, 0xFFFFFF, 3 * unit);
        painter.line({a.x + .5f, a.y + .5f}, {b.x + .5f, b.y + .5f}, options_.theme.accentFill, 1.5f * unit);
        const LONG dx = std::abs(to.x - from.x) + 1, dy = std::abs(to.y - from.y) + 1;
        const auto text = dx <= 1 || dy <= 1 ? std::format(L"{} px", std::max(dx, dy)) :
            std::format(L"{} × {}  ∕  {:.0f} px", dx, dy, std::hypot(dx, dy));
        drawLabel(painter, text, {(a.x + b.x) / 2, (a.y + b.y) / 2 + 10 * unit}, true);
    };
    for (const auto& [from, to] : lines_) measure(from, to);
    if (drag_ == Drag::Measure) {
        POINT end = pointer_;
        if (straight_) {
            const auto to = straighten(spot(start_), spot(end), false);
            end = {std::lround(to.x), std::lround(to.y)};
        }
        measure(start_, end);
        return;
    }
    if (measured_) return;
    const auto area = rectOf(around_);
    const auto at = spot(pointer_);
    const auto color = options_.theme.accentFill;
    painter.line({area.left, at.y + .5f}, {area.right, at.y + .5f}, color, unit);
    painter.line({at.x + .5f, area.top}, {at.x + .5f, area.bottom}, color, unit);
    const float tick = 5 * unit;
    for (const float x : {area.left + .5f, area.right - .5f}) painter.line({x, at.y - tick}, {x, at.y + tick}, color, unit);
    for (const float y : {area.top + .5f, area.bottom - .5f}) painter.line({at.x - tick, y}, {at.x + tick, y}, color, unit);
    drawLabel(painter, std::format(L"{} × {}", around_.right - around_.left, around_.bottom - around_.top), {at.x + 14 * unit, at.y + 14 * unit});
}

void View::drawShapes(Painter& painter) {
    std::vector<std::pair<Shape, Microsoft::WRL::ComPtr<ID2D1Bitmap>>> fresh;
    const auto blur = [&](const Shape& shape) {
        auto found = std::ranges::find_if(blurred_, [&](const auto& item) { return samePlace(item.first, shape); });
        if (found == blurred_.end()) {
            const auto box = bounds(shape);
            auto part = crop(shot_, {static_cast<LONG>(std::floor(box.left)), static_cast<LONG>(std::floor(box.top)),
                static_cast<LONG>(std::ceil(box.right)), static_cast<LONG>(std::ceil(box.bottom))});
            if (part.empty()) return;
            pixelate(part, {0, 0, part.width, part.height}, hidingBlock(shape));
            fresh.emplace_back(shape, painter.bitmap(part));
        } else fresh.push_back(*found);
        if (const auto& picture = fresh.back().second) {
            const auto box = bounds(shape);
            const auto size = picture->GetPixelSize();
            const float left = std::max(0.f, std::floor(box.left)), top = std::max(0.f, std::floor(box.top));
            painter.target()->DrawBitmap(picture.Get(), D2D1::RectF(left, top, left + size.width, top + size.height), 1, D2D1_BITMAP_INTERPOLATION_MODE_NEAREST_NEIGHBOR);
        }
    };
    painter.target()->PushAxisAlignedClip(rectOf(selection_), D2D1_ANTIALIAS_MODE_ALIASED);
    std::vector<Shape> shown;
    for (std::size_t i = 0; i < drawing_.shapes().size(); ++i) shown.push_back(drag_ == Drag::Shape && chosen_ == i ? current_ : drawing_.shapes()[i]);
    if (drag_ == Drag::Draw || typing_) shown.push_back(current_);
    for (const auto& shape : shown) if (shape.tool == Tool::Blur) blur(shape);
    for (const auto& shape : shown) painter.shape(shape);
    blurred_ = std::move(fresh);
    const float unit = scale();
    if (typing_) {
        const auto place = painter.caret(current_);
        painter.line(place, {place.x, place.y + textSize(current_) * 1.33f}, current_.color, std::max(1.f, 1.5f * unit));
    }
    if (chosen_ && *chosen_ < shown.size()) {
        const auto box = bounds(shown[*chosen_]);
        const float pad = 5 * unit;
        painter.frame({box.left - pad, box.top - pad, box.right + pad, box.bottom + pad}, options_.theme.accentFill, 1.5f * unit, 0, true);
    }
    painter.target()->PopAxisAlignedClip();
}

void View::drawHint(Painter& painter) const {
    std::string_view key;
    switch (options_.mode) {
    case Mode::Region: key = "screen.hint.region"; break;
    case Mode::Window: key = "screen.hint.window"; break;
    case Mode::Text: key = "screen.hint.text"; break;
    case Mode::Code: key = "screen.hint.code"; break;
    case Mode::Color: key = "screen.hint.color"; break;
    case Mode::Ruler: key = "screen.hint.ruler"; break;
    case Mode::Lens: key = "screen.hint.lens"; break;
    case Mode::Scroll: key = "screen.hint.scroll"; break;
    case Mode::Record: key = "screen.hint.record"; break;
    case Mode::Pin: key = "screen.hint.pin"; break;
    default: return;
    }
    if (drag_ != Drag::None) return;
    const auto area = rectOf(clip(monitor(pointer_).area, shot_));
    const bool covered = pointer_.y < area.top + 90 * scale();
    drawLabel(painter, label(key), {(area.left + area.right) / 2, covered ? area.bottom - 60 * scale() : area.top + 24 * scale()}, true);
}

void View::draw(Painter& painter) {
    if (!bitmap_) bitmap_ = painter.bitmap(shot_);
    const auto whole = D2D1::RectF(0, 0, static_cast<float>(shot_.width), static_cast<float>(shot_.height));
    auto* target = painter.target();
    if (options_.mode == Mode::Lens) {
        const auto at = spot(pointer_);
        target->SetTransform(D2D1::Matrix3x2F::Scale(zoom_, zoom_, at));
        if (bitmap_) target->DrawBitmap(bitmap_.Get(), whole, 1, zoom_ >= 3 ? D2D1_BITMAP_INTERPOLATION_MODE_NEAREST_NEIGHBOR : D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
        target->SetTransform(D2D1::Matrix3x2F::Identity());
        drawHint(painter);
        return;
    }
    if (bitmap_) target->DrawBitmap(bitmap_.Get(), whole, 1, D2D1_BITMAP_INTERPOLATION_MODE_NEAREST_NEIGHBOR);
    if (options_.mode == Mode::Color) {
        drawLoupe(painter);
        drawHint(painter);
        return;
    }
    if (options_.mode == Mode::Ruler) {
        drawRuler(painter);
        drawHint(painter);
        return;
    }
    const float unit = scale();
    const auto accent = options_.theme.accentFill;
    if (!editing_) {
        RECT area = selection_;
        const bool hovering = hollow(area);
        if (hovering) {
            const auto* over = targetAt(targets_, pointer_);
            area = over ? over->area : clip(monitor(pointer_).area, shot_);
        }
        drawShade(painter, area);
        painter.frame(rectOf(area), accent, (hovering ? 3 : 2) * unit);
        const POINT corner{area.left, area.top};
        drawLabel(painter, std::format(L"{} × {}", area.right - area.left, area.bottom - area.top),
            {static_cast<float>(area.left), static_cast<float>(area.top) - 32 * unit}, false, &corner);
        if (options_.mode != Mode::Window) drawLoupe(painter);
        drawHint(painter);
        return;
    }
    drawShade(painter, selection_);
    drawShapes(painter);
    painter.frame(D2D1::RectF(selection_.left - unit, selection_.top - unit, selection_.right + unit, selection_.bottom + unit), accent, unit * 1.5f);
    if (tool_ == Tool::Select) {
        for (const auto place : handles()) {
            const float size = 4 * unit;
            painter.fill({place.x - size, place.y - size, place.x + size, place.y + size}, 0xFFFFFF);
            painter.frame({place.x - size, place.y - size, place.x + size, place.y + size}, accent, unit);
        }
    }
    const POINT corner{selection_.left, selection_.top};
    if (drag_ == Drag::Resize || drag_ == Drag::Move || drag_ == Drag::None)
        drawLabel(painter, std::format(L"{} × {}", selection_.right - selection_.left, selection_.bottom - selection_.top),
            {static_cast<float>(selection_.left), static_cast<float>(selection_.top) - 34 * unit}, false, &corner);
    if (drag_ == Drag::None || drag_ == Drag::Shape) drawBars(painter);
}

}
