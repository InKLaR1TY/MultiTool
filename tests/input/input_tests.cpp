#include "input.h"
#include "test.h"

#include <windows.h>

using namespace mt;

MT_TEST(double_tap_fires_on_second_release) {
    DoubleTapDetector detector(VK_CONTROL);
    MT_CHECK(!detector.onEvent({InputKind::KeyDown, VK_LCONTROL, 0}));
    MT_CHECK(!detector.onEvent({InputKind::KeyUp, VK_LCONTROL, 30}));
    MT_CHECK(!detector.onEvent({InputKind::KeyDown, VK_RCONTROL, 230}));
    MT_CHECK(detector.onEvent({InputKind::KeyUp, VK_RCONTROL, 300}));
    MT_CHECK(!detector.onEvent({InputKind::KeyUp, VK_RCONTROL, 301}));
}

MT_TEST(double_tap_at_an_ordinary_pace) {
    const auto taps = [](std::uint64_t held, std::uint64_t second, std::uint64_t heldAgain) {
        DoubleTapDetector detector(VK_CONTROL);
        detector.onEvent({InputKind::KeyDown, VK_LCONTROL, 1000});
        detector.onEvent({InputKind::KeyUp, VK_LCONTROL, 1000 + held});
        detector.onEvent({InputKind::KeyDown, VK_LCONTROL, 1000 + second});
        return detector.onEvent({InputKind::KeyUp, VK_LCONTROL, 1000 + second + heldAgain});
    };
    MT_CHECK(taps(110, 240, 110));
    MT_CHECK(taps(90, 300, 120));
    MT_CHECK(!taps(90, 301, 60));
    MT_CHECK(!taps(90, 200, 301));
}

MT_TEST(double_tap_breakers) {
    const InputEvent interruptions[] = {{InputKind::Mouse}, {InputKind::Focus}, {InputKind::KeyDown, 'C', 10},
        {InputKind::KeyDown, VK_LCONTROL, 10}, {InputKind::KeyDown, VK_RCONTROL, 10}};
    for (const auto event : interruptions) {
        DoubleTapDetector detector(VK_CONTROL);
        MT_CHECK(!detector.onEvent({InputKind::KeyDown, VK_LCONTROL, 0}));
        MT_CHECK(!detector.onEvent(event));
        MT_CHECK(!detector.onEvent({InputKind::KeyUp, VK_LCONTROL, 20}));
        if (event.key && event.key != VK_LCONTROL) MT_CHECK(!detector.onEvent({InputKind::KeyUp, event.key, 25}));
        MT_CHECK(!detector.onEvent({InputKind::KeyDown, VK_LCONTROL, 80}));
        MT_CHECK(!detector.onEvent({InputKind::KeyUp, VK_LCONTROL, 100}));
    }
    DoubleTapDetector detector(VK_CONTROL);
    detector.onEvent({InputKind::KeyDown, VK_LCONTROL, 0});
    detector.onEvent({InputKind::KeyUp, VK_LCONTROL, 10});
    detector.onEvent({InputKind::KeyDown, VK_LCONTROL, 320});
    MT_CHECK(!detector.onEvent({InputKind::KeyUp, VK_LCONTROL, 350}));
}

MT_TEST(wheel_short_click_and_drag) {
    const MouseEvent down{MouseKind::Down, MouseButton::Middle, 20, -10, -10};
    const MouseEvent up{MouseKind::Up, MouseButton::Middle, 50};
    WheelHoldDetector detector;
    const auto begin = detector.onEvent(down);
    MT_CHECK(begin.swallow);
    MT_EQ(begin.command, GestureCommand::Prewarm);
    const auto click = detector.onEvent(up);
    MT_CHECK(click.swallow);
    MT_EQ(click.command, GestureCommand::ReplayClick);
    detector.onEvent(down);
    MT_EQ(detector.onEvent({MouseKind::Move, MouseButton::None, 30, -4, -10}).command, GestureCommand::None);
    const auto drag = detector.onEvent({MouseKind::Move, MouseButton::None, 31, -4, -9});
    MT_CHECK(!drag.swallow);
    MT_EQ(drag.command, GestureCommand::ReplayDown);
    MT_CHECK(!detector.onEvent(up).swallow);
    MT_CHECK(!detector.onEvent({MouseKind::Move, MouseButton::None, 300, 0, 0}).swallow);
}

MT_TEST(wheel_hold_and_explorer_instant_movement) {
    WheelHoldDetector detector;
    MouseEvent down{MouseKind::Down, MouseButton::Middle, 10};
    detector.onEvent(down);
    MT_EQ(detector.onEvent({MouseKind::Deadline, MouseButton::None, 189}).command, GestureCommand::None);
    MT_EQ(detector.onEvent({MouseKind::Deadline, MouseButton::None, 190}).command, GestureCommand::Show);
    const auto release = detector.onEvent({MouseKind::Up, MouseButton::Middle, 200, 40, 80});
    MT_CHECK(release.swallow);
    MT_EQ(release.command, GestureCommand::Release);
    down.instant = true;
    detector.onEvent(down);
    MT_EQ(detector.onEvent({MouseKind::Move, MouseButton::None, 11, 7, 0}).command, GestureCommand::Show);
}

MT_TEST(wheel_exclusions_injection_and_second_button) {
    WheelHoldDetector detector(MouseButton::X2);
    MouseEvent down{MouseKind::Down, MouseButton::X2};
    down.excluded = true;
    MT_CHECK(!detector.onEvent(down).swallow);
    down.excluded = false;
    down.injected = true;
    MT_CHECK(!detector.onEvent(down).swallow);
    down.injected = false;
    MT_CHECK(detector.onEvent(down).swallow);
    MouseEvent up{MouseKind::Up, MouseButton::X2, 5};
    up.injected = true;
    MT_CHECK(!detector.onEvent(up).swallow);
    const auto second = detector.onEvent({MouseKind::Down, MouseButton::Left, 15});
    MT_CHECK(!second.swallow);
    MT_EQ(second.command, GestureCommand::Cancel);
    up.injected = false;
    MT_CHECK(!detector.onEvent(up).swallow);
}

MT_TEST(hotkey_parser) {
    MT_EQ(parseHotkey(" doubleCTRL "), (Hotkey{0, VK_CONTROL, true}));
    MT_EQ(parseHotkey("DoubleShift"), (Hotkey{0, VK_SHIFT, true}));
    MT_EQ(parseHotkey("DoubleAlt"), (Hotkey{0, VK_MENU, true}));
    MT_EQ(parseHotkey("WIN + Ctrl + F24"), (Hotkey{MOD_WIN | MOD_CONTROL, VK_F24, false}));
    MT_EQ(parseHotkey("alt+Shift+k"), (Hotkey{MOD_ALT | MOD_SHIFT, 'K', false}));
    MT_EQ(parseHotkey(""), Hotkey{});
    for (const auto invalid : {"Ctrl+Ctrl+A", "K+Ctrl", "Ctrl++K", "Ctrl+", "F25", "Ctrl+DoubleAlt", "A"}) {
        MT_CHECK(!parseHotkey(invalid));
    }
}

MT_TEST(double_tap_forgets_keys_whose_release_was_missed) {
    const auto tap = [](DoubleTapDetector& detector, std::uint64_t time) {
        detector.onEvent({InputKind::KeyDown, VK_LCONTROL, time});
        detector.onEvent({InputKind::KeyUp, VK_LCONTROL, time + 30});
        detector.onEvent({InputKind::KeyDown, VK_LCONTROL, time + 100});
        return detector.onEvent({InputKind::KeyUp, VK_LCONTROL, time + 130});
    };
    DoubleTapDetector detector(VK_CONTROL);
    detector.onEvent({InputKind::KeyDown, 'L', 0});
    MT_CHECK(!tap(detector, 1000));
    detector.onEvent({InputKind::Mouse});
    MT_CHECK(!tap(detector, 2000));
    detector.onEvent({InputKind::Focus});
    MT_CHECK(tap(detector, 3000));
    detector.onEvent({InputKind::KeyDown, 'L', 4000});
    detector.configure(VK_CONTROL, 300);
    MT_CHECK(tap(detector, 5000));
}

MT_TEST(double_tap_ignores_fake_key_255) {
    DoubleTapDetector detector(VK_CONTROL);
    detector.onEvent({InputKind::KeyDown, 255, 0});
    detector.onEvent({InputKind::KeyDown, VK_LCONTROL, 10});
    detector.onEvent({InputKind::KeyDown, 255, 15});
    detector.onEvent({InputKind::KeyUp, VK_LCONTROL, 40});
    detector.onEvent({InputKind::KeyDown, VK_LCONTROL, 100});
    MT_CHECK(detector.onEvent({InputKind::KeyUp, VK_LCONTROL, 130}));
}
