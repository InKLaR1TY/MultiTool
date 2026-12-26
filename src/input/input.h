#pragma once

#include <bitset>
#include <cstdint>
#include <optional>
#include <string_view>

namespace mt {

enum class InputKind { KeyDown, KeyUp, Mouse, Focus };

struct InputEvent {
    InputKind kind;
    unsigned key = 0;
    std::uint64_t time = 0;
};

class DoubleTapDetector {
public:
    explicit DoubleTapDetector(unsigned key = 0, unsigned interval = 300) noexcept;
    bool onEvent(InputEvent event) noexcept;
    void configure(unsigned key, unsigned interval) noexcept;

private:
    static constexpr unsigned fakeKey = 255;
    unsigned key_;
    unsigned interval_;
    std::bitset<256> down_;
    bool clean_ = false;
    std::optional<std::uint64_t> firstPress_;
    std::uint64_t lastPress_ = 0;
    bool firstReleased_ = false;
};

enum class MouseButton { None, Left, Right, Middle, X1, X2 };
enum class MouseKind { Down, Up, Move, Scroll, Deadline, Abort };
enum class GestureCommand { None, Prewarm, Show, Release, Cancel, ReplayClick, ReplayDown };

struct MouseEvent {
    MouseKind kind;
    MouseButton button = MouseButton::None;
    std::uint64_t time = 0;
    int x = 0;
    int y = 0;
    bool excluded = false;
    bool instant = false;
    bool injected = false;
};

bool withinTolerance(int fromX, int fromY, int x, int y, unsigned tolerance) noexcept;

struct GestureDecision {
    bool swallow = false;
    GestureCommand command = GestureCommand::None;
};

class WheelHoldDetector {
public:
    explicit WheelHoldDetector(MouseButton button = MouseButton::Middle, unsigned holdMs = 180,
        unsigned tolerance = 6) noexcept;
    GestureDecision onEvent(MouseEvent event) noexcept;
    void setInstant(bool instant) noexcept { origin_.instant = instant; }

private:
    enum class Phase { Idle, Pending, Shown };
    MouseButton button_;
    unsigned holdMs_;
    unsigned tolerance_;
    Phase phase_ = Phase::Idle;
    MouseEvent origin_{};
};

struct Hotkey {
    unsigned modifiers = 0;
    unsigned key = 0;
    bool doubleTap = false;
    bool operator==(const Hotkey&) const = default;
};

std::optional<Hotkey> parseHotkey(std::string_view value);

}
