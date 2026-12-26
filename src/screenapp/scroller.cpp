#include "bar.h"
#include "screen/capture.h"
#include "screen/stitch.h"
#include "tasks.h"

namespace mt::screenapp {
namespace {

void wheel(int notches) {
    INPUT input{};
    input.type = INPUT_MOUSE;
    input.mi.dwFlags = MOUSEEVENTF_WHEEL;
    input.mi.mouseData = static_cast<DWORD>(-WHEEL_DELTA * notches);
    SendInput(1, &input, sizeof(input));
}

bool pressed(int key) { return (GetAsyncKeyState(key) & 0x8001) != 0; }

screen::Image settled(RECT area) {
    pumpFor(90);
    auto last = screen::capture(area);
    for (int i = 0; i < 12; ++i) {
        pumpFor(60);
        auto next = screen::capture(area);
        if (next.pixels == last.pixels) return next;
        last = std::move(next);
    }
    return last;
}

}

void scrollCapture(const Settings& settings, RECT area) {
    POINT before{};
    GetCursorPos(&before);
    const POINT middle{(area.left + area.right) / 2, (area.top + area.bottom) / 2};
    if (const HWND window = GetAncestor(WindowFromPoint(middle), GA_ROOT)) palette::forceForeground(window);
    SetCursorPos(middle.x, middle.y);
    Bar bar(settings.theme(), area, true, false);
    bar.show(label("screen.scrolling", L"0"));
    static_cast<void>(pressed(VK_ESCAPE));
    screen::Stitcher stitcher(static_cast<int>(settings.root["screen"]["scrollLimit"].asInt(30000)));
    stitcher.add(settled(area));
    int same = 0, notches = 1;
    bool partial = false, full = false;
    bool cancelled = false;
    const auto away = [&] {
        POINT now{};
        GetCursorPos(&now);
        return std::abs(now.x - middle.x) > 40 || std::abs(now.y - middle.y) > 40;
    };
    const int first = stitcher.height();
    while (bar.choice() == Bar::Choice::None) {
        if (pressed(VK_ESCAPE)) {
            cancelled = true;
            break;
        }
        if (away()) {
            bar.show(label("screen.scroll_paused"));
            pumpFor(60);
            continue;
        }
        const int height = stitcher.height();
        wheel(notches);
        const auto step = stitcher.add(settled(area));
        bar.show(label("screen.scrolling", std::to_wstring(stitcher.height())));
        if (step == screen::Stitcher::Step::Same) {
            if (++same == 2) break;
            continue;
        }
        same = 0;
        if (step != screen::Stitcher::Step::Added) {
            partial = step == screen::Stitcher::Step::Lost;
            full = !partial;
            break;
        }
        const int gained = stitcher.height() - height;
        if (gained * (notches + 1) / notches < (area.bottom - area.top) / 2 && notches < 5) ++notches;
    }
    if (!away()) SetCursorPos(before.x, before.y);
    if (cancelled || bar.choice() == Bar::Choice::Cancel) return;
    const auto image = stitcher.result();
    if (image.empty()) return notify("screen.error.capture", {}, true);
    const auto file = outputFile(settings, false, "png");
    const bool copied = screen::copyToClipboard(bar.handle(), image);
    ShowWindow(bar.handle(), SW_HIDE);
    if (file.empty() || !screen::save(image, file)) return notify(copied ? "screen.error.save_copied" : "screen.error.save", {}, true);
    const bool still = stitcher.height() == first && bar.choice() == Bar::Choice::None;
    notify(full ? "screen.saved_limit" : still ? "screen.saved_still" : partial ? "screen.saved_partial" : "screen.saved", file.native());
}

}
