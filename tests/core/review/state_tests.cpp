#include "input.h"
#include "json.h"
#include "paths.h"
#include "settings.h"
#include "strings.h"
#include "system.h"
#include "test.h"
#include "win_handle.h"

#include <windows.h>

#include <algorithm>
#include <chrono>
#include <iostream>
#include <string>
#include <thread>

using namespace mt;

namespace {

class DataFolder {
public:
    DataFolder() : path(executableDir() / (L"review-settings-" + std::to_wstring(GetCurrentProcessId()))) {
        MT_CHECK(SetEnvironmentVariableW(L"MULTITOOL_DATA_DIR", path.c_str()));
    }

    ~DataFolder() {
        SetEnvironmentVariableW(L"MULTITOOL_DATA_DIR", nullptr);
        std::error_code ignored;
        std::filesystem::remove_all(path, ignored);
    }

    std::filesystem::path path;
};

bool doubleTap(DoubleTapDetector& detector, unsigned key, std::uint64_t time) {
    detector.onEvent({InputKind::KeyDown, key, time});
    detector.onEvent({InputKind::KeyUp, key, time + 40});
    detector.onEvent({InputKind::KeyDown, key, time + 120});
    return detector.onEvent({InputKind::KeyUp, key, time + 160});
}

}

MT_TEST(double_tap_survives_win_l_and_unlock) {
    DoubleTapDetector detector(VK_CONTROL);
    MT_CHECK(doubleTap(detector, VK_LCONTROL, 0));
    detector.onEvent({InputKind::KeyDown, VK_LWIN, 1000});
    detector.onEvent({InputKind::KeyDown, 'L', 1050});
    detector.onEvent({InputKind::Focus});
    detector.onEvent({InputKind::Focus});
    MT_CHECK(doubleTap(detector, VK_LCONTROL, 60000));
}

MT_TEST(double_tap_survives_ctrl_shift_esc_into_elevated_task_manager) {
    DoubleTapDetector detector(VK_CONTROL);
    detector.onEvent({InputKind::KeyDown, VK_LCONTROL, 0});
    detector.onEvent({InputKind::KeyDown, VK_LSHIFT, 20});
    detector.onEvent({InputKind::KeyDown, VK_ESCAPE, 40});
    detector.onEvent({InputKind::Focus});
    detector.onEvent({InputKind::Focus});
    MT_CHECK(doubleTap(detector, VK_LCONTROL, 60000));
}

MT_TEST(wrong_section_type_does_not_throw_in_core_lookup) {
    const DataFolder data;
    MT_CHECK(writeFileAtomic(data.path / L"settings.json",
        R"({"gesture":false,"menu":[],"hotkeys":7,"text":null,"doubleTapMs":"fast","disabledActions":{},"custom":1})"));
    auto settings = Settings::load();
    auto& root = settings.root;
    bool threw = false;
    try {
        (void)root["gesture"]["instantIn"];
        (void)root["menu"]["styleClick"];
        (void)root["text"]["exclude"];
    } catch (const std::exception& error) {
        std::cout << "lookup_exception=" << error.what() << '\n';
        threw = true;
    }
    MT_CHECK(!threw);
    MT_EQ(root["gesture"]["instantIn"].asArray().size(), 1U);
    MT_EQ(root["hotkeys"]["menu"].asString(), "DoubleCtrl");
    MT_EQ(root["doubleTapMs"].asInt(), 300);
    MT_CHECK(root["disabledActions"].isArray());
    MT_EQ(root["custom"].asInt(), 1);
}

MT_TEST(corrupt_settings_are_kept_before_being_overwritten) {
    const DataFolder data;
    for (int round = 0; round < 5; ++round) {
        MT_CHECK(writeFileAtomic(data.path / L"settings.json",
            R"({"language":"en","mine":"edited by hand )" + std::to_string(round) + R"(",})"));
        MT_CHECK(Settings::load().save(nullptr));
        bool kept = false;
        std::size_t copies = 0;
        for (const auto& entry : std::filesystem::directory_iterator(data.path)) {
            if (!entry.path().filename().native().starts_with(L"settings.json.corrupt-")) continue;
            ++copies;
            const auto text = readFile(entry.path());
            kept = kept || (text && text->find("edited by hand " + std::to_string(round)) != std::string::npos);
        }
        MT_CHECK(kept);
        MT_EQ(copies, static_cast<std::size_t>(std::min(round + 1, 3)));
        std::this_thread::sleep_for(std::chrono::milliseconds(3));
    }
}

MT_TEST(autostart_off_keeps_the_entry_of_another_copy) {
    const auto path = L"Software\\MultiTool.Test." + std::to_wstring(GetCurrentProcessId());
    const auto cleanup = [&] { RegDeleteTreeW(HKEY_CURRENT_USER, path.c_str()); };
    const auto present = [&] {
        return RegGetValueW(HKEY_CURRENT_USER, path.c_str(), L"MultiTool", RRF_RT_REG_SZ, nullptr, nullptr, nullptr) == ERROR_SUCCESS;
    };
    const std::filesystem::path own = L"C:\\Папка с пробелом\\mt-core.exe";
    const auto off = core::setAutostart(false, own, path.c_str());
    const auto on = core::setAutostart(true, own, path.c_str());
    const bool written = present();
    const auto other = core::setAutostart(false, L"D:\\other\\mt-core.exe", path.c_str());
    const bool survived = present();
    const auto removed = core::setAutostart(false, L"c:\\папка С пробелом\\MT-core.exe", path.c_str());
    const bool gone = !present();
    cleanup();
    MT_EQ(off, 0UL);
    MT_EQ(on, 0UL);
    MT_CHECK(written);
    MT_EQ(other, 0UL);
    MT_CHECK(survived);
    MT_EQ(removed, 0UL);
    MT_CHECK(gone);
}

MT_TEST(pointer_lookup_cost_and_hung_window_on_private_desktop) {
    DWORD other = 0;
    GetWindowThreadProcessId(GetShellWindow(), &other);
    double perMove = 0;
    double inspect = 0;
    double hung = 0;
    bool found = false;
    std::thread([&] {
        const auto name = L"MultiToolReview" + std::to_wstring(GetCurrentProcessId());
        const HDESK desktop = CreateDesktopW(name.c_str(), nullptr, nullptr, 0, GENERIC_ALL, nullptr);
        if (!desktop || !SetThreadDesktop(desktop)) return;
        const WinHandle ready(CreateEventW(nullptr, TRUE, FALSE, nullptr));
        const WinHandle finish(CreateEventW(nullptr, TRUE, FALSE, nullptr));
        std::thread owner([&] {
            SetThreadDesktop(desktop);
            const HWND window = CreateWindowExW(WS_EX_TOPMOST, L"STATIC", L"hung", WS_POPUP | WS_VISIBLE, 0, 0, 400, 400,
                nullptr, nullptr, nullptr, nullptr);
            SetEvent(ready.get());
            WaitForSingleObject(finish.get(), INFINITE);
            DestroyWindow(window);
        });
        WaitForSingleObject(ready.get(), INFINITE);
        using Clock = std::chrono::steady_clock;
        const auto microseconds = [](Clock::duration value) { return std::chrono::duration<double, std::micro>(value).count(); };
        auto start = Clock::now();
        found = core::pointerTarget({20, 20}).process == GetCurrentProcessId();
        hung = microseconds(Clock::now() - start);
        const auto entries = *parseJson(R"(["blender.exe","acad.exe","LTspice.exe","FreeCAD.exe","SLDWORKS.exe","Photoshop.exe","explorer.exe"])");
        int matches = 0;
        start = Clock::now();
        for (int i = 0; i < 20000; ++i) {
            core::pointerTarget({i % 400, 20});
            for (const auto& entry : entries.asArray()) {
                const auto value = utf8ToWide(entry.asString());
                if (value && equalsIgnoreCase(*value, L"chrome.exe")) ++matches;
            }
        }
        perMove = microseconds(Clock::now() - start) / 20000;
        start = Clock::now();
        for (int i = 0; i < 2000; ++i) core::inspectProcess(other);
        inspect = microseconds(Clock::now() - start) / 2000;
        SetEvent(finish.get());
        owner.join();
        CloseDesktop(desktop);
    }).join();
    std::cout << "per_move_us=" << perMove << " inspect_us=" << inspect << " hung_window_us=" << hung << '\n';
    MT_CHECK(found);
    MT_CHECK(hung < 5000);
    MT_CHECK(perMove < 50);
}
