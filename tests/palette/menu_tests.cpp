#include "app.h"
#include "startup.h"

#include "shared/i18n.h"
#include "shared/paths.h"
#include "test.h"

#include <uiautomation.h>
#include <wrl/client.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <exception>
#include <iostream>
#include <thread>

using namespace mt;
using namespace mt::palette;
using Microsoft::WRL::ComPtr;

namespace {

Model model(ContextKind kind) {
    Settings settings;
    settings.root = parseJson(*readFile(assetsDir() / L"defaults" / L"settings.json")).value();
    settings.root["language"] = "ru";
    Model result(std::move(settings), parseJson(*readFile(assetsDir() / L"defaults" / L"menus.json")).value(), {});
    result.context.kind = kind;
    if (kind == ContextKind::Text) result.context.text = "ghbdtn";
    if (kind == ContextKind::Files) result.context.files = {L"C:\\none\\a.png"};
    return result;
}

HDESK privateDesktop() {
    static const HDESK desktop = [] {
        const auto name = L"MultiToolTest" + std::to_wstring(GetCurrentProcessId());
        return CreateDesktopW(name.c_str(), nullptr, nullptr, 0, GENERIC_ALL, nullptr);
    }();
    return desktop;
}

void isolated(const std::function<void()>& body) {
    MT_CHECK(privateDesktop());
    std::exception_ptr failure;
    std::thread([&] {
        try {
            MT_CHECK(SetThreadDesktop(privateDesktop()));
            MT_CHECK(SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED)));
            body();
        } catch (...) {
            failure = std::current_exception();
        }
        CoUninitialize();
    }).join();
    if (failure) std::rethrow_exception(failure);
}

void pump(int milliseconds) {
    const auto end = GetTickCount64() + static_cast<ULONGLONG>(milliseconds);
    do {
        MSG message{};
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
        Sleep(2);
    } while (GetTickCount64() < end);
}

struct Recorder {
    Recorder() {
        events.run = [this](MenuNode node) { ran.push_back(node.id); };
        events.closed = [this] { ++closed; };
        events.control = [](WPARAM, LPARAM) {};
        events.type = [this](wchar_t c) { typed += c; };
        const auto work = screenAt({0, 0}).work;
        middle = {(work.left + work.right) / 2, (work.top + work.bottom) / 2};
    }
    POINT north(float distance) const {
        return {middle.x, middle.y - std::lround(distance * screenAt(middle).scale)};
    }
    MenuEvents events;
    std::vector<std::string> ran;
    std::wstring typed;
    int closed = 0;
    POINT middle{};
};

std::vector<HWND> buttons(HWND window) {
    std::vector<HWND> result;
    for (HWND child = nullptr; (child = FindWindowExW(window, child, L"BUTTON", nullptr)) != nullptr;) result.push_back(child);
    return result;
}

}

MT_TEST(hold_guard_closes_when_the_core_is_gone) {
    HoldGuard guard;
    MT_CHECK(!guard.lost(true, true, {1, 1}, 1000));
    MT_CHECK(guard.lost(false, true, {1, 1}, 1001));
}

MT_TEST(hold_guard_closes_after_a_missed_release) {
    HoldGuard seen;
    MT_CHECK(!seen.lost(true, true, {1, 1}, 1000));
    MT_CHECK(!seen.lost(true, true, {1, 1}, 90000));
    MT_CHECK(!seen.lost(true, false, {2, 1}, 90999));
    MT_CHECK(seen.lost(true, false, {3, 1}, 91000));
    HoldGuard unseen;
    MT_CHECK(!unseen.lost(true, false, {1, 1}, 1000));
    MT_CHECK(!unseen.lost(true, false, {2, 1}, 14000));
    MT_CHECK(!unseen.lost(true, false, {2, 1}, 28999));
    MT_CHECK(unseen.lost(true, false, {2, 1}, 29000));
}

MT_TEST(release_time_is_restored_from_the_message) {
    const auto message = [](std::uint64_t stamp) { return static_cast<WPARAM>((stamp << 32) | 1); };
    MT_EQ(releaseTime(message(5000), 5120), 5000ULL);
    MT_EQ(releaseTime(message(0xFFFFFFF0), 0x1'0000'0010), 0xFFFFFFF0ULL);
    MT_EQ(releaseTime(1, 5120), 5120ULL);
    MT_EQ(releaseTime(message(9000), 5120), 5120ULL);
}

MT_TEST(release_is_measured_from_the_press_until_the_menu_is_seen) {
    isolated([] {
        Recorder recorder;
        Canvas canvas;
        const auto source = model(ContextKind::Files);
        const auto work = screenAt({0, 0}).work;
        const POINT presses[] = {{work.left + 40, recorder.middle.y}, {recorder.middle.x, work.top + 40},
            {work.right - 40, recorder.middle.y}, {work.left + 3, work.top + 3}};
        for (const auto press : presses) {
            for (const int delay : {-100, 0, 17, 60, 149, 400}) {
                RadialWindow window(recorder.events, true, false);
                window.attach(canvas, source, source.settings.theme());
                window.open(source.menu(false), press);
                window.release(press, GetTickCount64() + static_cast<ULONGLONG>(delay));
                MT_CHECK(recorder.ran.empty());
            }
        }

        RadialWindow late(recorder.events, true, false);
        late.attach(canvas, source, source.settings.theme());
        late.open(source.menu(false), recorder.middle);
        pump(200);
        late.release(recorder.north(80));
        MT_CHECK(recorder.ran.empty());
        MT_CHECK(late.opened());
    });
}

MT_TEST(release_on_an_item_nobody_saw_keeps_the_menu_open) {
    isolated([] {
        Recorder recorder;
        Canvas canvas;
        const auto source = model(ContextKind::Text);
        for (const int delay : {-100, 0, 60, 120}) {
            RadialWindow window(recorder.events, true, false);
            window.attach(canvas, source, source.settings.theme());
            window.open(source.menu(false), recorder.middle);
            window.release(recorder.north(80), GetTickCount64() + static_cast<ULONGLONG>(delay));
            MT_CHECK(recorder.ran.empty());
            MT_CHECK(window.opened());
        }
        RadialWindow window(recorder.events, true, false);
        window.attach(canvas, source, source.settings.theme());
        window.open(source.menu(false), recorder.middle);
        window.release(recorder.north(80), GetTickCount64() + 400);
        MT_EQ(recorder.ran.size(), 1U);
    });
}

MT_TEST(menu_leaves_the_focus_until_the_selection_is_read) {
    isolated([] {
        Recorder recorder;
        Canvas canvas;
        auto source = model(ContextKind::None);
        source.contextPending = true;
        RadialWindow window(recorder.events, false, false);
        window.attach(canvas, source, source.settings.theme());
        window.open(source.menu(false), recorder.middle);
        pump(100);
        MT_CHECK(window.waitsForContext());
        source.contextPending = false;
        pump(100);
        MT_CHECK(!window.waitsForContext());

        source.contextPending = true;
        RadialWindow silent(recorder.events, false, false);
        silent.attach(canvas, source, source.settings.theme());
        silent.open(source.menu(false), recorder.middle);
        pump(700);
        MT_CHECK(silent.opened() && !silent.waitsForContext());
    });
}

MT_TEST(next_menu_window_does_not_give_the_focus_back) {
    isolated([] {
        Recorder recorder;
        Canvas canvas;
        auto source = model(ContextKind::None);
        source.contextPending = true;
        RadialWindow first(recorder.events, false, false);
        recorder.events.front = [&] { return first.handle(); };
        PanelWindow next(recorder.events, MenuStyle::List, false, false);
        next.attach(canvas, source, source.settings.theme());
        next.open(source.menu(false), recorder.middle, PanelWindow::Placement::Morph, L"a");
        MT_CHECK(next.opened() && !next.waitsForContext());
    });
}

MT_TEST(waiting_menu_closes_when_another_program_comes_forward) {
    isolated([] {
        Recorder recorder;
        Canvas canvas;
        auto source = model(ContextKind::None);
        source.contextPending = true;
        HWND front = nullptr;
        recorder.events.front = [&] { return front; };
        RadialWindow window(recorder.events, false, false);
        window.attach(canvas, source, source.settings.theme());
        window.open(source.menu(false), recorder.middle);
        pump(60);
        MT_CHECK(window.opened() && window.waitsForContext());
        front = GetDesktopWindow();
        pump(400);
        MT_CHECK(!window.opened());
        MT_EQ(recorder.closed, 1);
    });
}

MT_TEST(late_context_rebuilds_the_open_menu) {
    isolated([] {
        Recorder recorder;
        Canvas canvas;
        auto source = model(ContextKind::None);
        source.contextPending = true;
        for (const bool away : {false, true}) {
            source.context = {};
            source.contextPending = true;
            RadialWindow window(recorder.events, true, false);
            window.attach(canvas, source, source.settings.theme());
            window.open(source.menu(false), recorder.middle);
            window.track(away ? recorder.north(80) : recorder.middle, GetTickCount64());
            source.context.kind = ContextKind::Text;
            source.context.text = "ghbdtn";
            source.contextPending = false;
            recorder.ran.clear();
            window.update(source.menu(false));
            pump(200);
            window.release(recorder.north(80));
            MT_EQ(recorder.ran.size(), 1U);
            MT_CHECK(recorder.ran[0] == (away ? "palette.input" : source.menu(false).children[0].id));
        }
    });
}

MT_TEST(list_opens_before_the_old_menu_hides_and_takes_its_keys) {
    isolated([] {
        Recorder recorder;
        Canvas canvas;
        const auto source = model(ContextKind::Text);
        RadialWindow radial(recorder.events, false, false);
        radial.attach(canvas, source, source.settings.theme());
        radial.open(source.menu(false), recorder.middle);
        PanelWindow panel(recorder.events, MenuStyle::List, false, false);
        panel.attach(canvas, source, source.settings.theme());
        for (const wchar_t c : {L'т', L'р'}) PostMessageW(radial.handle(), WM_CHAR, c, 0);
        handOver(&radial, panel, [&] {
            MT_CHECK(IsWindowVisible(radial.handle()));
            panel.open(source.menu(false), recorder.middle, PanelWindow::Placement::Morph, L"с");
            MT_CHECK(IsWindowVisible(radial.handle()) && IsWindowVisible(panel.handle()));
        });
        MT_CHECK(!IsWindowVisible(radial.handle()));
        pump(50);
        const auto edit = FindWindowExW(panel.handle(), nullptr, L"EDIT", nullptr);
        MT_CHECK(edit);
        MT_CHECK(windowText(edit) == L"стр");
        panel.append(L"о");
        MT_CHECK(windowText(edit) == L"стро");
        MT_CHECK(recorder.typed.empty() && recorder.closed == 0);
    });
}

MT_TEST(hold_list_ignores_a_release_without_movement) {
    isolated([] {
        Recorder recorder;
        Canvas canvas;
        const auto source = model(ContextKind::Text);
        for (const auto style : {MenuStyle::List, MenuStyle::Grid}) {
            PanelWindow panel(recorder.events, style, true, false);
            panel.attach(canvas, source, source.settings.theme());
            panel.open(source.menu(false), recorder.middle, PanelWindow::Placement::Cursor);
            pump(200);
            panel.release(recorder.middle);
            MT_CHECK(recorder.ran.empty() && panel.opened());
        }
    });
}

MT_TEST(pending_context_is_not_reported_as_empty) {
    auto source = model(ContextKind::None);
    source.contextPending = true;
    MT_CHECK(source.loading());
    MT_CHECK(source.contextLine() == label("palette.loading.context"));
    source.process = L"Explorer.EXE";
    const auto root = source.menu(false);
    const auto convert = std::ranges::find(root.children, std::string("file.convert"), &MenuNode::action);
    MT_CHECK(convert != root.children.end());
    MT_CHECK(source.display(*convert).disabled == label("palette.loading.targets"));
    source.contextPending = false;
    source.process.clear();
    MT_CHECK(source.contextLine() == label("palette.context.none"));
    source.unanswered = true;
    MT_CHECK(source.contextLine() == label("palette.context.unanswered"));
}

MT_TEST(items_without_a_path_are_explained) {
    auto source = model(ContextKind::None);
    source.contextError = "error.platform.no_path";
    source.contextPending = true;
    MT_CHECK(source.contextProblem().empty());
    source.contextPending = false;
    MT_CHECK(source.contextProblem() == label("palette.context.no_path"));
    MT_CHECK(source.contextLine() == source.contextProblem());
}

MT_TEST(waiting_for_cleanup_keeps_windows_responsive_and_menus_closed) {
    isolated([] {
        Recorder recorder;
        Canvas canvas;
        const auto source = model(ContextKind::Text);
        RadialWindow old(recorder.events, true, false);
        old.attach(canvas, source, source.settings.theme());
        old.open(source.menu(false), recorder.middle);
        old.guard(nullptr, VK_MBUTTON);
        old.hide();
        std::atomic<bool> done = false;
        LRESULT answered = 0;
        std::thread other([&, handle = old.handle()] {
            SetThreadDesktop(privateDesktop());
            DWORD_PTR result = 0;
            answered = SendMessageTimeoutW(handle, WM_NULL, 0, 0, SMTO_ABORTIFHUNG, 2000, &result);
            PostMessageW(handle, controlMessage(), 2, 0);
            Sleep(300);
            done = true;
        });
        pumpUntil([&] { return done.load(); });
        other.join();
        MT_CHECK(answered != 0);
        MT_CHECK(!IsWindowVisible(old.handle()) && !old.opened());
        MT_CHECK(recorder.closed == 0 && recorder.ran.empty());

        RadialWindow fresh(recorder.events, true, false);
        fresh.attach(canvas, source, source.settings.theme());
        fresh.open(source.menu(false), recorder.middle);
        MT_CHECK(fresh.opened() && IsWindowVisible(fresh.handle()));
    });
}

MT_TEST(result_window_controls_are_named_and_in_tab_order) {
    isolated([] {
        Canvas canvas;
        const auto& source = *new Model(model(ContextKind::Text));
        int closed = 0;
        ResultWindow window(canvas, source, source.settings.theme(), {[](std::string) {}, [&] { ++closed; }});
        ResultRequest request;
        request.action = "file.hash";
        request.errorKey = "palette.error.launch";
        request.errorDetail = "file.open (5)";
        window.open(std::move(request), {400, 400});
        const auto title = windowText(window.handle());
        MT_CHECK(title.find(label("palette.error.launch")) != std::wstring::npos);
        MT_CHECK(title.size() > label("palette.error.launch").size());
        const auto all = buttons(window.handle());
        MT_CHECK(all.size() >= 3);
        for (const auto button : all) MT_CHECK(!windowText(button).empty());
        std::vector<HWND> visited;
        for (std::size_t i = 0; i < all.size() + 2; ++i) {
            const HWND focus = GetFocus();
            MT_CHECK(focus);
            visited.push_back(focus);
            SendMessageW(focus, WM_KEYDOWN, VK_TAB, 0);
        }
        for (const auto button : all) MT_CHECK(std::ranges::find(visited, button) != visited.end());
        SendMessageW(all.back(), BM_CLICK, 0, 0);
        pump(200);
        MT_CHECK(closed > 0);
    });
}

MT_TEST(result_picker_mentions_its_key) {
    isolated([] {
        Canvas canvas;
        const auto& source = *new Model(model(ContextKind::Text));
        ResultWindow window(canvas, source, source.settings.theme(), {[](std::string) {}, [] {}});
        ResultRequest request;
        request.action = "text.upper";
        request.input = "abc";
        request.manual = true;
        window.open(std::move(request), {400, 400});
        const auto all = buttons(window.handle());
        MT_CHECK(std::ranges::any_of(all, [](HWND button) { return windowText(button).find(L"F4") != std::wstring::npos; }));
    });
}

MT_TEST(long_notices_are_wrapped) {
    Canvas canvas;
    const auto source = model(ContextKind::Text);
    ResultView view;
    fillResult(source, "text.upper", "ABC\nDEF\nGHI\nJKL\nMNO", view);
    const auto plain = resultSize(canvas, view);
    view.notice = label("error.platform.clipboard_changed");
    const auto noticed = resultSize(canvas, view);
    MT_CHECK(view.noticeHeight > 40);
    MT_CHECK(std::abs(noticed.y - plain.y - view.noticeHeight) < 0.01f);
    const auto toast = toastSize(canvas, {label("error.platform.clipboard_partial"), {}, ToastKind::Warning});
    MT_CHECK(toast.y > 50 && toast.x < 440);
}

MT_TEST(lost_render_target_is_recreated) {
    Canvas canvas;
    int calls = 0;
    canvas.expireTarget();
    canvas.paint({20, 20}, 1, 14, [&] {
        ++calls;
        canvas.fill({0, 0, 20, 20}, 0xFFFFFF);
    });
    MT_EQ(calls, 2);
    MT_CHECK(std::ranges::any_of(canvas.pixels(), [](std::uint8_t value) { return value == 255; }));
}

MT_TEST(submenus_expand_and_collapse_through_accessibility) {
    isolated([] {
        Recorder recorder;
        Canvas canvas;
        const auto source = model(ContextKind::Text);
        RadialWindow window(recorder.events, false, false);
        window.attach(canvas, source, source.settings.theme());
        window.open(source.menu(false), recorder.middle);
        pump(200);
        std::atomic<bool> done = false;
        std::string failure = "not finished";
        std::thread client([&, handle = window.handle()] {
            SetThreadDesktop(privateDesktop());
            CoInitializeEx(nullptr, COINIT_MULTITHREADED);
            failure = [&]() -> std::string {
                ComPtr<IUIAutomation> automation;
                if (FAILED(CoCreateInstance(CLSID_CUIAutomation, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&automation)))) return "client";
                ComPtr<IUIAutomationElement> root, item;
                if (FAILED(automation->ElementFromHandle(handle, &root)) || !root) return "root";
                VARIANT yes{};
                yes.vt = VT_BOOL;
                yes.boolVal = VARIANT_TRUE;
                ComPtr<IUIAutomationCondition> condition;
                automation->CreatePropertyCondition(UIA_IsExpandCollapsePatternAvailablePropertyId, yes, &condition);
                if (FAILED(root->FindFirst(TreeScope_Descendants, condition.Get(), &item)) || !item) return "item";
                ComPtr<IUIAutomationExpandCollapsePattern> pattern;
                if (FAILED(item->GetCurrentPatternAs(UIA_ExpandCollapsePatternId, IID_PPV_ARGS(&pattern))) || !pattern) return "pattern";
                const auto reaches = [&](ExpandCollapseState wanted) {
                    for (int i = 0; i < 50; ++i) {
                        ExpandCollapseState state{};
                        if (SUCCEEDED(pattern->get_CurrentExpandCollapseState(&state)) && state == wanted) return true;
                        Sleep(20);
                    }
                    return false;
                };
                if (!reaches(ExpandCollapseState_Collapsed)) return "initial state";
                if (FAILED(pattern->Expand()) || !reaches(ExpandCollapseState_Expanded)) return "expand";
                if (FAILED(pattern->Collapse()) || !reaches(ExpandCollapseState_Collapsed)) return "collapse";
                return {};
            }();
            CoUninitialize();
            done = true;
        });
        while (!done) pump(5);
        client.join();
        if (!failure.empty()) std::cout << "accessibility: " << failure << '\n';
        MT_CHECK(failure.empty());
    });
}
