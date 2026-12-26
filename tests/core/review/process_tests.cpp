#include "ipc.h"
#include "paths.h"
#include "process_launch.h"
#include "test.h"
#include "tray.h"

#include <windows.h>
#include <shellapi.h>

#include <algorithm>
#include <chrono>
#include <iostream>
#include <stdexcept>
#include <string>
#include <thread>

using namespace mt;
using namespace std::chrono_literals;

namespace {

struct Finder {
    DWORD process;
    HWND window = nullptr;
};

BOOL CALLBACK findCore(HWND window, LPARAM data) {
    auto& finder = *reinterpret_cast<Finder*>(data);
    DWORD process = 0;
    GetWindowThreadProcessId(window, &process);
    wchar_t name[64]{};
    GetClassNameW(window, name, 64);
    if (process != finder.process || std::wstring_view(name) != L"MultiTool.Core") return TRUE;
    finder.window = window;
    return FALSE;
}

class CopiedCore {
public:
    explicit CopiedCore(std::string_view settings) : id_(std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64())),
        directory(executableDir() / (L"review-core-" + id_)), name_(sessionPipeName() + L".test." + id_) {
        std::filesystem::create_directories(directory);
        std::filesystem::copy_file(executableDir() / L"mt-core.exe", directory / L"mt-core.exe");
        std::filesystem::copy_file(executableDir() / L"mt_review_palette.exe", directory / L"mt-palette.exe");
        std::filesystem::copy(executableDir() / L"assets", directory / L"assets", std::filesystem::copy_options::recursive);
        save(settings);
        SetEnvironmentVariableW(L"MULTITOOL_DATA_DIR", directory.c_str());
        std::string error;
        process = launchProcess(directory / L"mt-core.exe", {L"--test-instance", id_}, &error);
        SetEnvironmentVariableW(L"MULTITOOL_DATA_DIR", nullptr);
        if (!process) throw std::runtime_error(error);
        for (int i = 0; i < 200 && !call("ping").ok; ++i) std::this_thread::sleep_for(15ms);
        MT_CHECK(call("ping").ok);
    }

    ~CopiedCore() {
        call("quit");
        if (WaitForSingleObject(process.get(), 3000) != WAIT_OBJECT_0) {
            TerminateProcess(process.get(), 1);
            WaitForSingleObject(process.get(), 1000);
        }
        std::this_thread::sleep_for(400ms);
        std::error_code ignored;
        std::filesystem::remove_all(directory, ignored);
    }

    void save(std::string_view settings) const { MT_CHECK(writeFileAtomic(directory / L"settings.json", settings)); }

    PipeReply call(std::string_view type, const Json& payload = Json::Object{}) const {
        return pipeRequest(type, payload, 1000ms, name_);
    }

    PipeReply request(std::string_view type, std::chrono::milliseconds timeout) const {
        return pipeRequest(type, Json::Object{}, timeout, name_);
    }

    HWND window() const {
        Finder finder{GetProcessId(process.get())};
        EnumWindows(findCore, reinterpret_cast<LPARAM>(&finder));
        return finder.window;
    }

    std::string text(const wchar_t* file) const { return readFile(directory / file).value_or(std::string{}); }

private:
    std::wstring id_;

public:
    std::filesystem::path directory;
    WinHandle process;

private:
    std::wstring name_;
};

}

MT_TEST(tray_left_click_opens_one_palette) {
    CopiedCore core("{}");
    const HWND window = core.window();
    MT_CHECK(window);
    PostMessageW(window, core::trayMessage, 0, MAKELPARAM(WM_LBUTTONDOWN, 1));
    PostMessageW(window, core::trayMessage, 0, MAKELPARAM(WM_LBUTTONUP, 1));
    PostMessageW(window, core::trayMessage, 0, MAKELPARAM(NIN_SELECT, 1));
    std::this_thread::sleep_for(600ms);
    const auto log = core.text(L"palette.log");
    const auto launches = std::ranges::count(log, '\n');
    std::cout << "palettes_per_tray_click=" << launches << '\n';
    MT_EQ(launches, 1);
}

MT_TEST(hotkeys_can_be_swapped_without_conflict) {
    CopiedCore core(R"({"hotkeys":{"menu":"Ctrl+Alt+F23","text.layout":"Ctrl+Alt+F24"}})");
    MT_CHECK(core.text(L"logs/multitool.log").find("hotkey_conflict") == std::string::npos);
    core.save(R"({"hotkeys":{"menu":"Ctrl+Alt+F24","text.layout":"Ctrl+Alt+F23"}})");
    MT_CHECK(core.call("settings_changed").ok);
    const auto log = core.text(L"logs/multitool.log");
    std::cout << "log_after_swap=" << log << '\n';
    MT_CHECK(log.find("hotkey_conflict") == std::string::npos);
}

MT_TEST(hotkey_conflict_is_returned_to_the_settings_window) {
    CopiedCore core("{}");
    core.save(R"({"hotkeys":{"menu":"DoubleShift","text.layout":"DoubleShift","text.upper":"nonsense"}})");
    MT_CHECK(!core.call("settings_changed").ok);
    const auto reply = core.call("settings_changed");
    MT_EQ(reply.error, "core.hotkeys_failed");
    MT_EQ(reply.payload["failedHotkeys"], (Json{Json::Array{"text.upper", "menu"}}));
    core.save("{}");
    const auto fixed = core.call("settings_changed");
    MT_CHECK(fixed.ok && fixed.payload["failedHotkeys"].isArray() && fixed.payload["failedHotkeys"].asArray().empty());
}

MT_TEST(wrong_typed_settings_do_not_stop_the_core) {
    CopiedCore core(R"({"gesture":false,"menu":[],"hotkeys":3,"text":"x","language":{},"autostart":[],"doubleTapMs":"a"})");
    MT_CHECK(core.call("settings_changed").ok);
    MT_CHECK(core.call("show_menu", Json::Object{{"x", 10}, {"y", 10}}).ok);
    core.save("[1");
    MT_CHECK(!core.call("settings_changed").ok);
    MT_CHECK(core.call("ping").ok);
}

MT_TEST(timed_out_request_does_not_run_later) {
    CopiedCore core("{}");
    DWORD process = 0;
    const WinHandle thread(OpenThread(THREAD_SUSPEND_RESUME, FALSE, GetWindowThreadProcessId(core.window(), &process)));
    MT_CHECK(thread && process == GetProcessId(core.process.get()));
    core.save(R"({"language":"en"})");
    MT_CHECK(SuspendThread(thread.get()) != static_cast<DWORD>(-1));
    const auto paused = core.request("pause", 200ms);
    ResumeThread(thread.get());
    std::this_thread::sleep_for(300ms);
    const bool ran = core.call("status").payload["paused"].asBool();
    SuspendThread(thread.get());
    const auto changed = core.request("settings_changed", 200ms);
    ResumeThread(thread.get());
    std::this_thread::sleep_for(300ms);
    const auto language = core.call("status").payload["language"].asString();
    MT_CHECK(!paused.ok && !changed.ok);
    MT_CHECK(!ran);
    MT_EQ(language, "en");
}

MT_TEST(core_survives_client_that_connects_and_says_nothing) {
    CopiedCore core("{}");
    const auto name = sessionPipeName() + L".test." + core.directory.filename().native().substr(12);
    WinHandle idle;
    for (int i = 0; i < 100 && !idle; ++i) {
        std::this_thread::sleep_for(20ms);
        idle.reset(CreateFileW(name.c_str(), FILE_READ_DATA | FILE_WRITE_DATA | SYNCHRONIZE, 0, nullptr, OPEN_EXISTING, 0, nullptr));
    }
    MT_CHECK(idle);
    const auto start = std::chrono::steady_clock::now();
    PipeReply reply;
    do reply = core.call("ping");
    while (!reply.ok && std::chrono::steady_clock::now() - start < 4s);
    std::cout << "blocked_by_idle_client_ms="
        << std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count() << '\n';
    MT_CHECK(reply.ok);
}

MT_TEST(core_handles_do_not_leak_across_menu_launches) {
    CopiedCore core("{}");
    const Json payload = Json::Object{{"x", 10}, {"y", 10}, {"files", Json::Array{"C:\\Папка с пробелом\\файл.txt"}}};
    for (int i = 0; i < 5; ++i) MT_CHECK(core.call("show_menu", payload).ok);
    std::this_thread::sleep_for(800ms);
    core.call("status");
    DWORD before = 0;
    GetProcessHandleCount(core.process.get(), &before);
    for (int i = 0; i < 40; ++i) MT_CHECK(core.call("show_menu", payload).ok);
    for (int i = 0; i < 20; ++i) MT_CHECK(core.call("settings_changed").ok);
    std::this_thread::sleep_for(1200ms);
    core.call("status");
    DWORD after = 0;
    GetProcessHandleCount(core.process.get(), &after);
    std::cout << "handles_before=" << before << " after=" << after << '\n';
    MT_CHECK(after <= before + 5);
    MT_CHECK(std::filesystem::is_empty(core.directory / L"jobs"));
}
