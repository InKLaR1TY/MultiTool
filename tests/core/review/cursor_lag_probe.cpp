#include <windows.h>

#include <cstdio>
#include <cstdlib>

int main(int argc, char** argv) {
    const ULONGLONG duration = argc > 1 ? std::strtoull(argv[1], nullptr, 10) * 1000 : 60000;
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    const HWND window = CreateWindowExW(0, L"STATIC", L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, nullptr, nullptr);
    const RAWINPUTDEVICE device{1, 2, RIDEV_INPUTSINK, window};
    if (!RegisterRawInputDevices(&device, 1, sizeof(device))) return 1;
    POINT cached{};
    bool moving = false;
    unsigned events = 0;
    unsigned stops = 0;
    unsigned stale = 0;
    unsigned nearby = 0;
    unsigned settledWithin5ms = 0;
    POINT settled{};
    bool sampled = false;
    const ULONGLONG end = GetTickCount64() + duration;
    while (GetTickCount64() < end) {
        const DWORD wait = MsgWaitForMultipleObjectsEx(0, nullptr, moving ? (sampled ? 40 : 5) : 500, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
        if (wait == WAIT_TIMEOUT) {
            if (moving && !sampled) {
                GetCursorPos(&settled);
                sampled = true;
                continue;
            }
            if (moving) {
                POINT actual{};
                GetCursorPos(&actual);
                ++stops;
                if (actual.x != cached.x || actual.y != cached.y) {
                    ++stale;
                    if (std::abs(actual.x - cached.x) <= 10 && std::abs(actual.y - cached.y) <= 10) ++nearby;
                    if (actual.x == settled.x && actual.y == settled.y) ++settledWithin5ms;
                }
                moving = false;
            }
            continue;
        }
        MSG message{};
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
            if (message.message == WM_INPUT) {
                RAWINPUT raw{};
                UINT size = sizeof(raw);
                GetRawInputData(reinterpret_cast<HRAWINPUT>(message.lParam), RID_INPUT, &raw, &size, sizeof(RAWINPUTHEADER));
                GetCursorPos(&cached);
                moving = true;
                sampled = false;
                ++events;
            }
            DispatchMessageW(&message);
        }
    }
    std::printf("events=%u stops=%u cached_point_differs_after_stop=%u within_10px=%u final_position_reached_within_5ms=%u\n", events, stops, stale, nearby, settledWithin5ms);
}
