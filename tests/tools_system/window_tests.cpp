#include "place.h"
#include "switches.h"
#include "target.h"
#include "test.h"

#include "shared/paths.h"

#include <exception>
#include <map>
#include <thread>

using namespace mt;
using namespace mt::system;

namespace mt::system { web::Module module(); }

namespace {

bool same(const RECT& a, const RECT& b) { return EqualRect(&a, &b) != 0; }

struct HiddenWindow {
    HWND handle = CreateWindowExW(0, L"STATIC", L"mt-test", WS_POPUP, 10, 10, 200, 100, nullptr, nullptr, nullptr, nullptr);
    ~HiddenWindow() { DestroyWindow(handle); }
};

template<class Work>
void onHiddenDesktop(Work work) {
    std::exception_ptr failure;
    const auto desktop = CreateDesktopW(L"MultiToolSystemTest", nullptr, nullptr, 0, GENERIC_ALL, nullptr);
    MT_CHECK(desktop);
    std::thread([&] {
        try {
            MT_CHECK(SetThreadDesktop(desktop));
            SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
            work();
        } catch (...) { failure = std::current_exception(); }
    }).join();
    CloseDesktop(desktop);
    if (failure) std::rethrow_exception(failure);
}

std::string refusal(std::string_view operation, HWND target) {
    web::Call call;
    call.target = target;
    try { module().operations.find(operation)->second(Json::Object{}, call); } catch (const web::ToolError& error) { return error.key; }
    return {};
}

}

MT_TEST(neighbour_zones_meet_without_a_gap) {
    const RECT work{-1921, 40, 0, 1079};
    LONG edge = work.left;
    for (int i = 0; i < 3; ++i) {
        const auto part = zone(work, {3, 1, i, 0, 1, 1}, 0);
        MT_EQ(part.left, edge);
        MT_CHECK(part.top == 40 && part.bottom == 1079);
        edge = part.right;
    }
    MT_EQ(edge, work.right);
    MT_CHECK(same(zone({0, 0, 1200, 900}, {3, 1, 1, 0, 2, 1}, 0), {400, 0, 1200, 900}));
}

MT_TEST(zone_gap_is_equal_between_and_around) {
    const auto left = zone({0, 0, 1010, 510}, {2, 1, 0, 0, 1, 1}, 10), right = zone({0, 0, 1010, 510}, {2, 1, 1, 0, 1, 1}, 10);
    MT_CHECK(same(left, {10, 10, 500, 500}) && same(right, {510, 10, 1000, 500}));
}

MT_TEST(cells_outside_the_grid_are_refused) {
    MT_CHECK((Cells{3, 2, 1, 1, 2, 1}).valid());
    for (const Cells wrong : {Cells{0, 1, 0, 0, 1, 1}, Cells{3, 1, 2, 0, 2, 1}, Cells{3, 1, 3, 0, 1, 1}, Cells{3, 1, -1, 0, 1, 1}, Cells{3, 1, 0, 0, 0, 1}, Cells{25, 1, 0, 0, 1, 1}})
        MT_CHECK(!wrong.valid());
}

MT_TEST(moving_to_another_display_keeps_place_and_size) {
    const RECT first{0, 0, 1920, 1040}, second{1920, 0, 5760, 2080};
    MT_CHECK(same(moved({0, 0, 960, 1040}, first, second, 2), {1920, 0, 3840, 2080}));
    MT_CHECK(same(moved({1420, 540, 1920, 1040}, first, second, 1), {5260, 1580, 5760, 2080}));
    MT_CHECK(same(moved({710, 270, 1210, 770}, first, second, 1), {3590, 790, 4090, 1290}));
    const auto small = moved({1920, 0, 5700, 2000}, second, first, 1);
    MT_CHECK(small.left >= 0 && small.right <= 1920 && small.bottom <= 1040);
    const auto outside = moved({-300, -50, 200, 450}, first, second, 1);
    MT_CHECK(outside.left == 1920 && outside.top == 0);
}

MT_TEST(displays_go_round) {
    MT_EQ(nextDisplay(3, 0), 1u);
    MT_EQ(nextDisplay(3, 2), 0u);
}

MT_TEST(zone_returns_the_window_to_its_state) {
    onHiddenDesktop([] {
        const auto run = [](std::string_view operation, Json input) {
            web::Call call;
            return module().operations.find(operation)->second(input, call);
        };
        for (const bool maximized : {false, true}) for (const bool minimized : {false, true}) {
            const auto window = CreateWindowExW(0, L"STATIC", L"mt-test", WS_OVERLAPPEDWINDOW, 100, 120, 500, 400, nullptr, nullptr, nullptr, nullptr);
            WINDOWPLACEMENT first{sizeof(first)}, last{sizeof(last)};
            ShowWindow(window, SW_SHOWNA);
            GetWindowPlacement(window, &first);
            if (maximized) ShowWindow(window, SW_MAXIMIZE);
            if (minimized) ShowWindow(window, SW_MINIMIZE);
            const auto id = static_cast<std::int64_t>(reinterpret_cast<INT_PTR>(window));
            const auto answer = run("window.zone.apply", Json::Object{{"window", id}, {"display", 0}, {"gap", 0}, {"columns", 2}, {"rows", 1}, {"column", 0}, {"row", 0}, {"column_span", 1}, {"row_span", 1}});
            const bool placed = !IsZoomed(window) && !IsIconic(window) && answer["fits"].asBool();
            run("window.zone.restore", Json::Object{{"window", id}, {"before", answer["before"]}});
            const bool iconic = IsIconic(window) != 0;
            GetWindowPlacement(window, &last);
            if (iconic) ShowWindow(window, SW_RESTORE);
            const bool zoomed = IsZoomed(window) != 0;
            DestroyWindow(window);
            MT_CHECK(placed);
            MT_EQ(iconic, minimized);
            MT_EQ(zoomed, maximized);
            MT_CHECK(same(first.rcNormalPosition, last.rcNormalPosition));
        }
    });
}

MT_TEST(topmost_is_switched_and_back) {
    const HiddenWindow window;
    MT_CHECK(toggleTopmost(window.handle));
    MT_CHECK(GetWindowLongPtrW(window.handle, GWL_EXSTYLE) & WS_EX_TOPMOST);
    MT_CHECK(!toggleTopmost(window.handle));
    MT_CHECK(!(GetWindowLongPtrW(window.handle, GWL_EXSTYLE) & WS_EX_TOPMOST));
}

MT_TEST(opacity_returns_the_window_as_it_was) {
    const HiddenWindow plain;
    const auto style = GetWindowLongPtrW(plain.handle, GWL_EXSTYLE);
    setOpacity(plain.handle, 40);
    setOpacity(plain.handle, 70);
    MT_CHECK(opacityOf(plain.handle) == 70 && opacityChanged(plain.handle));
    resetOpacity(plain.handle);
    MT_CHECK(opacityOf(plain.handle) == 100 && !opacityChanged(plain.handle));
    MT_EQ(GetWindowLongPtrW(plain.handle, GWL_EXSTYLE), style);

    const HiddenWindow layered;
    SetWindowLongPtrW(layered.handle, GWL_EXSTYLE, WS_EX_LAYERED);
    SetLayeredWindowAttributes(layered.handle, RGB(1, 2, 3), 200, LWA_ALPHA | LWA_COLORKEY);
    setOpacity(layered.handle, 30);
    resetOpacity(layered.handle);
    COLORREF key = 0;
    BYTE alpha = 0;
    DWORD flags = 0;
    MT_CHECK(GetLayeredWindowAttributes(layered.handle, &key, &alpha, &flags));
    MT_CHECK(key == RGB(1, 2, 3) && alpha == 200 && flags == (LWA_ALPHA | LWA_COLORKEY));
}

MT_TEST(invisible_window_is_refused_as_too_low_opacity) {
    const HiddenWindow window;
    bool refused = false;
    try { setOpacity(window.handle, 5); } catch (const web::ToolError&) { refused = true; }
    MT_CHECK(refused && !opacityChanged(window.handle));
}

MT_TEST(missing_or_closed_target_is_explained) {
    HWND closed = nullptr;
    {
        const HiddenWindow window;
        closed = window.handle;
    }
    for (const auto operation : {"window.topmost.run", "window.monitor.run"}) {
        MT_EQ(refusal(operation, nullptr), "tools.window.none");
        MT_EQ(refusal(operation, closed), "tools.window.gone");
        MT_EQ(refusal(operation, GetShellWindow()), "tools.window.none");
    }
}

MT_TEST(microphones_are_muted_together_and_restored_exactly) {
    const auto memory = dataDir() / L"system-tests" / L"microphones.json";
    std::filesystem::remove(memory);
    std::map<std::string, bool> muted{{"a", false}, {"b", true}, {"c", false}};
    std::string stuck, oneWay;
    const auto run = [&] {
        std::vector<Microphone> devices;
        for (const auto& [id, off] : muted) devices.push_back({id, off, [&, id](bool mute) {
            if (id == stuck || (id == oneWay && !mute)) throw web::ToolError("stuck");
            muted[id] = mute;
        }, [&, id] { return muted[id]; }});
        try { return std::string(switchMicrophones(devices, memory) ? "off" : "on"); } catch (const web::ToolError& error) { return error.key; }
    };
    using State = std::map<std::string, bool>;
    MT_EQ(run(), "off");
    MT_CHECK((muted == State{{"a", true}, {"b", true}, {"c", true}}));
    MT_EQ(run(), "on");
    MT_CHECK((muted == State{{"a", false}, {"b", true}, {"c", false}}));
    stuck = "c";
    MT_EQ(run(), "stuck");
    MT_CHECK((muted == State{{"a", false}, {"b", true}, {"c", false}}));
    stuck.clear();
    run();
    stuck = "c";
    MT_EQ(run(), "stuck");
    MT_CHECK((muted == State{{"a", true}, {"b", true}, {"c", true}}));
    stuck.clear();
    muted.erase("c");
    MT_EQ(run(), "on");
    muted["c"] = true;
    MT_EQ(run(), "off");
    MT_EQ(run(), "on");
    MT_CHECK((muted == State{{"a", false}, {"b", true}, {"c", false}}));
    stuck = "c";
    oneWay = "a";
    MT_EQ(run(), "tools.mic.partly");
    MT_CHECK((muted == State{{"a", true}, {"b", true}, {"c", false}}));
    stuck.clear();
    oneWay.clear();
    MT_EQ(run(), "off");
    MT_EQ(run(), "on");
    MT_CHECK((muted == State{{"a", false}, {"b", true}, {"c", false}}));
    muted = {{"b", true}};
    MT_EQ(run(), "tools.mic.others");
    muted.clear();
    MT_EQ(run(), "tools.mic.none");
}
