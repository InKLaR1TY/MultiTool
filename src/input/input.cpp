#include "input.h"

#include <windows.h>

#include <array>
#include <charconv>

namespace mt {
namespace {

unsigned modifierKey(unsigned key) noexcept {
    switch (key) {
    case VK_LCONTROL: case VK_RCONTROL: return VK_CONTROL;
    case VK_LSHIFT: case VK_RSHIFT: return VK_SHIFT;
    case VK_LMENU: case VK_RMENU: return VK_MENU;
    default: return key;
    }
}

std::string_view trim(std::string_view value) {
    const auto start = value.find_first_not_of(" \t");
    if (start == value.npos) return {};
    return value.substr(start, value.find_last_not_of(" \t") - start + 1);
}

bool same(std::string_view a, std::string_view b) {
    if (a.size() != b.size()) return false;
    for (std::size_t i = 0; i < a.size(); ++i) {
        const char lower = a[i] >= 'A' && a[i] <= 'Z' ? static_cast<char>(a[i] + ('a' - 'A')) : a[i];
        if (lower != b[i]) return false;
    }
    return true;
}

unsigned primaryKey(std::string_view value) {
    if (value.size() == 1) {
        const char ch = value.front();
        if ((ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9')) return static_cast<unsigned>(ch);
        if (ch >= 'a' && ch <= 'z') return static_cast<unsigned>(ch - 'a' + 'A');
    }
    if (value.size() > 1 && (value.front() == 'f' || value.front() == 'F')) {
        unsigned number = 0;
        const auto end = value.data() + value.size();
        const auto parsed = std::from_chars(value.data() + 1, end, number);
        if (parsed.ec == std::errc{} && parsed.ptr == end && number >= 1 && number <= 24) {
            return VK_F1 + number - 1;
        }
    }
    constexpr std::pair<std::string_view, unsigned> keys[] = {
        {"space", VK_SPACE}, {"tab", VK_TAB}, {"enter", VK_RETURN}, {"esc", VK_ESCAPE},
        {"escape", VK_ESCAPE}, {"backspace", VK_BACK}, {"delete", VK_DELETE}, {"insert", VK_INSERT},
        {"home", VK_HOME}, {"end", VK_END}, {"pageup", VK_PRIOR}, {"pagedown", VK_NEXT},
        {"left", VK_LEFT}, {"right", VK_RIGHT}, {"up", VK_UP}, {"down", VK_DOWN},
        {"-", VK_OEM_MINUS}, {"=", VK_OEM_PLUS}, {",", VK_OEM_COMMA}, {".", VK_OEM_PERIOD},
        {"/", VK_OEM_2}, {";", VK_OEM_1}, {"'", VK_OEM_7}, {"`", VK_OEM_3},
        {"[", VK_OEM_4}, {"]", VK_OEM_6}, {"\\", VK_OEM_5}
    };
    for (const auto& [name, key] : keys) if (same(value, name)) return key;
    return 0;
}

}

DoubleTapDetector::DoubleTapDetector(unsigned key, unsigned interval) noexcept
    : key_(key), interval_(interval) {}

void DoubleTapDetector::configure(unsigned key, unsigned interval) noexcept {
    key_ = key;
    interval_ = interval;
    onEvent({InputKind::Focus});
}

bool DoubleTapDetector::onEvent(InputEvent event) noexcept {
    if (event.kind == InputKind::Mouse || event.kind == InputKind::Focus) {
        if (event.kind == InputKind::Focus) down_.reset();
        clean_ = false;
        firstPress_.reset();
        return false;
    }
    if (event.key >= fakeKey || !event.key) return false;
    const bool target = key_ && modifierKey(event.key) == key_;
    const bool wasDown = down_[event.key];
    if (event.kind == InputKind::KeyDown) {
        const bool solo = down_.none();
        down_[event.key] = true;
        clean_ = target && solo;
        lastPress_ = event.time;
        if (!clean_) {
            firstPress_.reset();
        } else if (!firstPress_ || !firstReleased_ || event.time - *firstPress_ > interval_) {
            firstPress_ = event.time;
            firstReleased_ = false;
        }
        return false;
    }
    down_[event.key] = false;
    if (!target || !wasDown || !clean_ || !firstPress_) return false;
    clean_ = false;
    if (event.time - lastPress_ > interval_) {
        firstPress_.reset();
        return false;
    }
    if (!firstReleased_) {
        firstReleased_ = true;
        return false;
    }
    firstPress_.reset();
    return true;
}

bool withinTolerance(int fromX, int fromY, int x, int y, unsigned tolerance) noexcept {
    const auto dx = static_cast<std::int64_t>(x) - fromX;
    const auto dy = static_cast<std::int64_t>(y) - fromY;
    const auto limit = static_cast<std::int64_t>(tolerance);
    return dx >= -limit && dx <= limit && dy >= -limit && dy <= limit && dx * dx + dy * dy <= limit * limit;
}

WheelHoldDetector::WheelHoldDetector(MouseButton button, unsigned holdMs, unsigned tolerance) noexcept
    : button_(button), holdMs_(holdMs), tolerance_(tolerance) {}

GestureDecision WheelHoldDetector::onEvent(MouseEvent event) noexcept {
    if (event.injected) return {};
    if (phase_ == Phase::Idle) {
        if (button_ == MouseButton::None || event.kind != MouseKind::Down || event.button != button_ || event.excluded) {
            return {};
        }
        origin_ = event;
        phase_ = Phase::Pending;
        return {true, GestureCommand::Prewarm};
    }
    if (event.kind == MouseKind::Abort || event.kind == MouseKind::Scroll ||
        (event.kind == MouseKind::Down && event.button != button_)) {
        phase_ = Phase::Idle;
        return {false, GestureCommand::Cancel};
    }
    if (event.kind == MouseKind::Up && event.button == button_) {
        const auto command = phase_ == Phase::Shown ? GestureCommand::Release : GestureCommand::ReplayClick;
        phase_ = Phase::Idle;
        return {true, command};
    }
    if (event.kind == MouseKind::Down && event.button == button_) return {true, GestureCommand::None};
    if (phase_ == Phase::Shown) return {};

    const bool moved = event.kind == MouseKind::Move &&
        !withinTolerance(origin_.x, origin_.y, event.x, event.y, tolerance_);
    if (moved && !origin_.instant && event.time - origin_.time < holdMs_) {
        phase_ = Phase::Idle;
        return {false, GestureCommand::ReplayDown};
    }
    if ((moved && origin_.instant) ||
        ((event.kind == MouseKind::Deadline || event.kind == MouseKind::Move) && event.time - origin_.time >= holdMs_)) {
        phase_ = Phase::Shown;
        return {false, GestureCommand::Show};
    }
    return {};
}

std::optional<Hotkey> parseHotkey(std::string_view value) {
    value = trim(value);
    if (value.empty()) return Hotkey{};
    if (same(value, "doublectrl")) return Hotkey{0, VK_CONTROL, true};
    if (same(value, "doubleshift")) return Hotkey{0, VK_SHIFT, true};
    if (same(value, "doublealt")) return Hotkey{0, VK_MENU, true};

    Hotkey result;
    while (true) {
        const auto separator = value.find('+');
        const auto token = trim(value.substr(0, separator));
        if (separator == value.npos) {
            result.key = primaryKey(token);
            if (!result.key || (!result.modifiers && (result.key < VK_F1 || result.key > VK_F24))) return std::nullopt;
            return result;
        }
        unsigned flag = 0;
        if (same(token, "ctrl") || same(token, "control")) flag = MOD_CONTROL;
        if (same(token, "shift")) flag = MOD_SHIFT;
        if (same(token, "alt")) flag = MOD_ALT;
        if (same(token, "win")) flag = MOD_WIN;
        if (!flag || (result.modifiers & flag)) return std::nullopt;
        result.modifiers |= flag;
        value.remove_prefix(separator + 1);
    }
}

}
