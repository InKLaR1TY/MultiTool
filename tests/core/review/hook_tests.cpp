#include "win_handle.h"
#include "input.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <iostream>
#include <random>
#include <string>
#include <thread>
#include <vector>

#define private public
#include "mouse_hook.h"
#undef private
#include "test.h"

namespace fake {

std::atomic<ULONGLONG> clock = 100000;
std::vector<INPUT> sent;
std::vector<ULONGLONG> sentAt;
std::vector<UINT> posted;
int failSends = 0;
POINT cursor{};
DWORD process = 4242;

UINT send(UINT count, INPUT* inputs, int) {
    if (failSends) {
        --failSends;
        return 0;
    }
    for (UINT i = 0; i < count; ++i) {
        sent.push_back(inputs[i]);
        sentAt.push_back(clock);
    }
    return count;
}

BOOL post(HWND, UINT message, WPARAM, LPARAM) {
    posted.push_back(message);
    return TRUE;
}

HHOOK noHook(int, HOOKPROC, HINSTANCE, DWORD) {
    return nullptr;
}

ULONGLONG tick() { return clock; }

BOOL cursorPosition(POINT* point) {
    *point = cursor;
    return TRUE;
}

HWND windowAt(POINT) { return reinterpret_cast<HWND>(1); }

DWORD windowOwner(HWND, DWORD* owner) {
    *owner = process;
    return 1;
}

void reset() {
    sent.clear();
    sentAt.clear();
    posted.clear();
    failSends = 0;
    process = 4242;
}

}

#undef PostMessageW
#undef SetWindowsHookExW
#define SendInput fake::send
#define PostMessageW fake::post
#define SetWindowsHookExW fake::noHook
#define GetTickCount64 fake::tick
#define GetCursorPos fake::cursorPosition
#define WindowFromPoint fake::windowAt
#define GetWindowThreadProcessId fake::windowOwner
#include "../../../src/core/mouse_hook.cpp"
#undef SendInput
#undef PostMessageW
#undef SetWindowsHookExW
#undef GetTickCount64
#undef GetCursorPos
#undef WindowFromPoint
#undef GetWindowThreadProcessId

using namespace mt;
using namespace mt::core;

namespace {

void prepare(MouseHook& hook) {
    fake::reset();
    hook.button_ = MouseButton::Middle;
    hook.holdMs_ = 180;
    hook.appliedConfig_ = static_cast<unsigned>(MouseButton::Middle) | (180U << 3) | (6U << 13);
    hook.detector_ = WheelHoldDetector(MouseButton::Middle, 180, 6);
}

void know(MouseHook& hook, bool allowed, bool instant) {
    hook.learn(fake::process, !allowed ? Verdict::Excluded : instant ? Verdict::Instant : Verdict::Allowed);
}

bool feed(MouseHook& hook, WPARAM message, POINT point, DWORD flags = 0) {
    fake::cursor = point;
    MSLLHOOKSTRUCT input{};
    input.pt = point;
    input.flags = flags;
    return hook.onMouse(message, input);
}

}

MT_TEST(hold_starts_when_cache_lags_by_one_pixel) {
    MouseHook hook;
    prepare(hook);
    know(hook, true, false);
    feed(hook, WM_MOUSEMOVE, {500, 500});
    MT_CHECK(feed(hook, WM_MBUTTONDOWN, {501, 500}));
}

MT_TEST(hold_starts_when_clicking_during_movement_at_1000_hz) {
    MouseHook hook;
    prepare(hook);
    int captured = 0;
    for (int attempt = 0; attempt < 100; ++attempt) {
        for (int x = 0; x < 20; ++x) {
            if (x == 1) know(hook, true, false);
            feed(hook, WM_MOUSEMOVE, {x, attempt});
            ++fake::clock;
        }
        if (feed(hook, WM_MBUTTONDOWN, {19, attempt})) ++captured;
        feed(hook, WM_MBUTTONUP, {19, attempt});
        hook.dispatch(fake::clock);
    }
    std::cout << "captured_with_cache_one_event_behind=" << captured << "/100\n";
    MT_EQ(captured, 100);
}

MT_TEST(failed_palette_replays_click_at_original_point_promptly) {
    MouseHook hook;
    prepare(hook);
    know(hook, true, false);
    MT_CHECK(feed(hook, WM_MBUTTONDOWN, {500, 500}));
    hook.dispatch(fake::clock);
    fake::clock += 200;
    hook.dispatch(fake::clock);
    MT_CHECK(feed(hook, WM_MBUTTONUP, {500, 500}));
    const ULONGLONG released = fake::clock;
    for (int i = 0; i < 100; ++i) {
        fake::clock += 10;
        feed(hook, WM_MOUSEMOVE, {500 + i % 4, 500});
        hook.dispatch(fake::clock);
    }
    MT_EQ(fake::sent.size(), 2U);
    std::cout << "late_click_ms_after_release=" << fake::sentAt[0] - released << '\n';
    MT_CHECK(fake::sentAt[1] - released <= 150);
    MT_CHECK(!hook.capture_.active());
}

MT_TEST(late_click_is_dropped_when_the_cursor_left_the_origin) {
    for (const bool releasedFirst : {true, false}) {
        MouseHook hook;
        prepare(hook);
        know(hook, true, false);
        MT_CHECK(feed(hook, WM_MBUTTONDOWN, {500, 500}));
        hook.dispatch(fake::clock);
        fake::clock += 200;
        hook.dispatch(fake::clock);
        if (releasedFirst) MT_CHECK(feed(hook, WM_MBUTTONUP, {500, 500}));
        for (int i = 0; i < 100; ++i) {
            fake::clock += 10;
            feed(hook, WM_MOUSEMOVE, {500 + i * 5, 500});
            hook.dispatch(fake::clock);
        }
        if (!releasedFirst) MT_CHECK(feed(hook, WM_MBUTTONUP, {995, 500}));
        hook.dispatch(fake::clock);
        MT_CHECK(fake::sent.empty());
        MT_CHECK(!hook.capture_.active());
        MT_CHECK(feed(hook, WM_MBUTTONDOWN, {995, 500}));
    }
}

MT_TEST(unknown_process_is_swallowed_and_replayed_at_once_when_excluded) {
    MouseHook hook;
    prepare(hook);
    MT_CHECK(feed(hook, WM_MBUTTONDOWN, {500, 500}));
    hook.dispatch(fake::clock);
    MT_CHECK(std::ranges::count(fake::posted, mousePrewarmMessage) == 1);
    know(hook, false, false);
    fake::clock += 3;
    hook.onAnswer(hook.captureId_, 0);
    hook.dispatch(fake::clock);
    MT_EQ(fake::sent.size(), 1U);
    MT_CHECK((fake::sent[0].mi.dwFlags & MOUSEEVENTF_MIDDLEDOWN) != 0);
    MT_CHECK(!feed(hook, WM_MBUTTONUP, {500, 500}));
    MT_CHECK(!feed(hook, WM_MBUTTONDOWN, {500, 500}));
    MT_EQ(fake::posted.back(), mouseTargetMessage);
    MT_CHECK(!feed(hook, WM_MBUTTONUP, {500, 500}));
    fake::process = 0;
    MT_CHECK(!feed(hook, WM_MBUTTONDOWN, {500, 500}));
}

MT_TEST(late_instant_verdict_opens_the_menu_on_movement) {
    MouseHook hook;
    prepare(hook);
    MT_CHECK(feed(hook, WM_MBUTTONDOWN, {500, 500}));
    hook.dispatch(fake::clock);
    hook.onAnswer(hook.captureId_, 2);
    fake::clock += 5;
    feed(hook, WM_MOUSEMOVE, {520, 500});
    hook.dispatch(fake::clock);
    MT_EQ(std::ranges::count(fake::posted, mouseShowMessage), 1);
    MT_CHECK(fake::sent.empty());
}

MT_TEST(second_press_before_the_menu_is_replayed_in_order) {
    MouseHook hook;
    prepare(hook);
    know(hook, true, false);
    feed(hook, WM_MBUTTONDOWN, {500, 500});
    hook.dispatch(fake::clock);
    fake::clock += 200;
    hook.dispatch(fake::clock);
    MT_CHECK(feed(hook, WM_MBUTTONUP, {500, 500}));
    MT_CHECK(feed(hook, WM_MBUTTONDOWN, {500, 500}));
    MT_CHECK(feed(hook, WM_MBUTTONUP, {500, 500}));
    hook.dispatch(fake::clock);
    std::vector<bool> releases;
    for (const auto& input : fake::sent) releases.push_back((input.mi.dwFlags & MOUSEEVENTF_MIDDLEUP) != 0);
    MT_EQ(releases, (std::vector<bool>{false, true, false, true}));
    MT_CHECK(!hook.capture_.active());
}

MT_TEST(verdict_table_replaces_old_processes) {
    VerdictTable table;
    MT_EQ(table.find(0), Verdict::Unknown);
    table.store(0, Verdict::Allowed);
    MT_EQ(table.find(0), Verdict::Unknown);
    for (DWORD process = 1; process <= VerdictTable::capacity + 1; ++process) table.store(process, Verdict::Allowed);
    MT_EQ(table.find(1), Verdict::Unknown);
    MT_EQ(table.find(2), Verdict::Allowed);
    table.store(2, Verdict::Excluded);
    MT_EQ(table.find(2), Verdict::Excluded);
    MT_EQ(table.find(VerdictTable::capacity + 1), Verdict::Allowed);
    table.clear();
    MT_EQ(table.find(2), Verdict::Unknown);
}

MT_TEST(injected_movement_does_not_reinstall_a_healthy_hook) {
    MouseHook hook;
    prepare(hook);
    hook.wake_.reset(CreateEventW(nullptr, FALSE, FALSE, nullptr));
    hook.thread_ = std::thread([] {});
    int reinstalls = 0;
    for (int i = 0; i < 1000; ++i) {
        feed(hook, WM_MOUSEMOVE, {i, 0}, LLMHF_INJECTED);
        hook.monitorRawInput();
        if (hook.reinstall_.exchange(false)) ++reinstalls;
        fake::clock += 10;
    }
    std::cout << "reinstalls_in_10s_of_injected_movement=" << reinstalls << '\n';
    MT_EQ(reinstalls, 0);
}

MT_TEST(failed_hook_install_reports_once) {
    MouseHook hook;
    prepare(hook);
    hook.wake_.reset(CreateEventW(nullptr, FALSE, FALSE, nullptr));
    hook.thread_ = std::thread([] {});
    for (int i = 0; i < 1000; ++i) {
        hook.monitorRawInput();
        if (hook.reinstall_.exchange(false)) hook.install();
        fake::clock += 10;
    }
    const auto errors = std::ranges::count(fake::posted, mouseErrorMessage);
    std::cout << "error_notifications_in_10s=" << errors << '\n';
    MT_CHECK(errors <= 1);
}

MT_TEST(fuzz_middle_button_never_sticks) {
    std::mt19937 random(20261224);
    const auto pick = [&](int limit) { return static_cast<int>(random() % static_cast<unsigned>(limit)); };
    int stuck = 0;
    int unmatched = 0;
    int captures = 0;
    std::string shortest;
    for (int round = 0; round < 200000; ++round) {
        MouseHook hook;
        prepare(hook);
        POINT point{100, 100};
        bool physical = false;
        bool left = false;
        bool visible = false;
        std::size_t consumed = 0;
        std::string trace;
        const int earlier = unmatched;
        const auto observe = [&](bool down) {
            if (visible == down) ++unmatched;
            trace += visible == down ? "[BAD " : "[";
            trace += down ? "app-down]" : "app-up]";
            visible = down;
        };
        const auto drain = [&] {
            for (; consumed < fake::sent.size(); ++consumed) observe((fake::sent[consumed].mi.dwFlags & MOUSEEVENTF_MIDDLEDOWN) != 0);
        };
        const auto pump = [&] {
            hook.dispatch(fake::clock);
            drain();
        };
        const auto toggle = [&] {
            physical = !physical;
            trace += physical ? " DOWN" : " UP";
            if (!feed(hook, physical ? WM_MBUTTONDOWN : WM_MBUTTONUP, point)) observe(physical);
        };
        for (int step = 0; step < 30; ++step) {
            if (unmatched != earlier) break;
            const int kind = pick(9);
            if (kind > 1) trace += " k" + std::to_string(kind);
            switch (kind) {
            case 0: case 1: toggle(); break;
            case 2: point.x += pick(15) - 7; feed(hook, WM_MOUSEMOVE, point); break;
            case 3: left = !left; feed(hook, left ? WM_LBUTTONDOWN : WM_LBUTTONUP, point); break;
            case 4: if (!pick(4)) feed(hook, WM_MOUSEWHEEL, point); break;
            case 5: fake::clock += pick(250); break;
            case 6:
                if (hook.captureId_ && !hook.holdDue_) {
                    if (pick(3)) {
                        hook.menuDue_ = 0;
                        hook.capture_.confirmMenu();
                    } else {
                        hook.cancel();
                    }
                }
                break;
            case 7: if (!pick(8)) hook.cancel(); break;
            case 8: know(hook, pick(8) != 0, pick(2) != 0); break;
            }
            fake::failSends = pick(40) ? 0 : 1;
            if (fake::failSends) trace += " sendfail";
            pump();
        }
        fake::failSends = 0;
        if (physical) toggle();
        for (int i = 0; i < 150; ++i) {
            fake::clock += 10;
            pump();
        }
        captures += static_cast<int>(hook.captureId_);
        if (visible) ++stuck;
        if (unmatched != earlier && (shortest.empty() || trace.size() < shortest.size())) shortest = trace;
    }
    std::cout << "fuzz_captures=" << captures << " stuck=" << stuck << " unmatched=" << unmatched << '\n';
    std::cout << "shortest=" << shortest << '\n';
    MT_CHECK(captures > 1000);
    MT_EQ(stuck, 0);
    MT_EQ(unmatched, 0);
}
