#include "core/capture.h"
#include "automation/automation.h"
#include "ipc.h"
#include "paths.h"
#include "process_launch.h"
#include "strings.h"
#include "test.h"

#include <chrono>
#include <iostream>
#include <stdexcept>
#include <thread>

using namespace mt;
using namespace mt::core;
using namespace std::chrono_literals;

namespace {

class TestCore {
public:
    TestCore() : id_(std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64())),
        data_(executableDir().parent_path() / (L"core-test-" + id_)), name_(sessionPipeName() + L".test." + id_) {
        std::filesystem::create_directory(data_);
    }

    ~TestCore() {
        if (process && WaitForSingleObject(process.get(), 0) == WAIT_TIMEOUT) {
            TerminateProcess(process.get(), 1);
            WaitForSingleObject(process.get(), 1000);
        }
        std::error_code ignored;
        std::filesystem::remove_all(data_, ignored);
    }

    WinHandle start(bool memory = false, HANDLE output = nullptr) {
        wchar_t old[32768]{};
        const DWORD length = GetEnvironmentVariableW(L"MULTITOOL_DATA_DIR", old, static_cast<DWORD>(std::size(old)));
        MT_CHECK(SetEnvironmentVariableW(L"MULTITOOL_DATA_DIR", data_.c_str()));
        std::string error;
        const auto executable = executableDir() / L"mt-core.exe";
        WinHandle child;
        if (memory) {
            std::wstring line = L'"' + executable.native() + L"\" --self-test-memory --test-instance " + id_;
            STARTUPINFOW startup{};
            startup.cb = sizeof(startup);
            startup.dwFlags = STARTF_USESTDHANDLES;
            startup.hStdOutput = output;
            startup.hStdError = output;
            PROCESS_INFORMATION info{};
            if (CreateProcessW(executable.c_str(), line.data(), nullptr, nullptr, TRUE, 0, nullptr, nullptr, &startup, &info)) {
                CloseHandle(info.hThread);
                child.reset(info.hProcess);
            } else {
                error = "CreateProcessW (" + std::to_string(GetLastError()) + ")";
            }
        } else {
            child = launchProcess(executable, {L"--test-instance", id_}, &error);
        }
        MT_CHECK(SetEnvironmentVariableW(L"MULTITOOL_DATA_DIR", length ? old : nullptr));
        if (!child) throw std::runtime_error(error);
        return child;
    }

    PipeReply call(std::string_view type, const Json& payload = Json::Object{}) const {
        return pipeRequest(type, payload, 500ms, name_);
    }

    bool write(std::wstring_view name, std::string_view value) const {
        return writeFileAtomic(data_ / name, value);
    }

    void settings(std::string_view value) const {
        std::string error;
        if (!writeFileAtomic(data_ / L"settings.json", value, &error)) throw std::runtime_error(error);
    }

    const auto& directory() const { return data_; }

    WinHandle process;

private:
    std::wstring id_;
    std::filesystem::path data_;
    std::wstring name_;
};

void exited(HANDLE process) {
    MT_EQ(WaitForSingleObject(process, 4000), WAIT_OBJECT_0);
    DWORD code = 1;
    MT_CHECK(GetExitCodeProcess(process, &code));
    MT_EQ(code, 0UL);
}

}

MT_TEST(core_pipe_lifecycle_and_idle_memory) {
    TestCore core;
    core.process = core.start();
    PipeReply ping;
    const auto end = std::chrono::steady_clock::now() + 3s;
    do {
        ping = core.call("ping");
        if (ping.ok) break;
        std::this_thread::sleep_for(15ms);
    } while (std::chrono::steady_clock::now() < end);
    if (!ping.ok) throw std::runtime_error(ping.error);
    MT_EQ(ping.payload["pid"].asInt(), GetProcessId(core.process.get()));
    auto duplicate = core.start();
    if (WaitForSingleObject(duplicate.get(), 1000) != WAIT_OBJECT_0) {
        TerminateProcess(duplicate.get(), 1);
        WaitForSingleObject(duplicate.get(), 1000);
        MT_CHECK(false);
    }
    exited(duplicate.get());

    auto status = core.call("status");
    MT_CHECK(status.ok);
    MT_CHECK(!status.payload["paused"].asBool(true));
    const auto memory = status.payload["privateWorkingSetBytes"].asInt();
    MT_CHECK(memory > 0);
    std::cout << "idle_private_working_set_bytes=" << memory << '\n';
    MT_CHECK(core.call("pause").payload["paused"].asBool());
    MT_CHECK(core.call("status").payload["paused"].asBool());
    const auto resumed = core.call("resume");
    MT_CHECK(resumed.ok);
    MT_CHECK(!resumed.payload["paused"].asBool(true));
    core.settings(R"({"language":"en"})");
    MT_CHECK(core.call("settings_changed").ok);
    MT_CHECK(core.call("alarms_changed").payload["next"].asInt(-1) == 0);
    MT_CHECK(core.write(L"alarms.json", R"({"alarms":[{"at":4102444800},{"at":4102444900}]})"));
    MT_CHECK(core.call("alarms_changed").payload["next"].asInt() == 4102444800);
    const auto state = core.call("alarm_state");
    MT_CHECK(state.ok && !state.payload["ready"].asBool(true) && state.payload["shown"].asArray().empty());
    MT_EQ(core.call("notify", Json::Object{{"message", "x"}, {"alarms", Json::Array{"a@1"}}}).error, "core.notification_unavailable");
    MT_CHECK(core.call("alarm_state").payload["shown"].asArray().empty());
    MT_CHECK(core.write(L"alarms.json", "{"));
    MT_CHECK(core.call("alarms_changed").ok && core.call("ping").ok);
    const Json limited = Json::Object{{"action", "system.awake"}, {"params", Json::Object{{"on", true}, {"display", false}, {"minutes", 5}}}};
    MT_CHECK(core.call("run_action", limited).payload["awakeUntil"].asInt() > 0);
    MT_CHECK(core.call("status").payload["awake"].asBool());
    MT_CHECK(!core.call("run_action", Json::Object{{"action", "system.awake"}}).payload["awake"].asBool(true));
    MT_CHECK(!core.call("run_action", Json::Object{{"action", "system.awake"}, {"params", Json::Object{{"minutes", -1}}}}).ok);
    MT_EQ(core.call("status").payload["language"].asString(), "en");
    const Json autoLayout = Json::Object{{"action", "text.autolayout"}};
    const auto layoutOn = core.call("run_action", autoLayout);
    MT_CHECK(layoutOn.ok && layoutOn.payload["enabled"].asBool());
    MT_CHECK(core.call("settings_changed").ok);
    const auto layoutOff = core.call("run_action", autoLayout);
    MT_CHECK(layoutOff.ok && !layoutOff.payload["enabled"].asBool(true));
    MT_EQ(core.call("run_action", Json::Object{{"action", "file.convert"}}).error, "core.invalid_payload");
    MT_EQ(core.call("show_menu", Json::Object{{"x", "wrong"}}).error, "core.invalid_payload");
    MT_EQ(core.call("notify").error, "core.invalid_payload");
    MT_EQ(core.call("not_allowed").error, "pipe.unknown_type");
    const auto quit = core.call("quit");
    if (!quit.ok) throw std::runtime_error(quit.error);
    exited(core.process.get());
}

MT_TEST(core_trigger_does_not_feed_worker_outputs_back_into_the_folder) {
    TestCore core;
    const auto watched = core.directory() / L"watch";
    std::filesystem::create_directory(watched);
    MT_CHECK(core.write(L"watch/older.txt", "existing"));
    const mt::Json trigger = Json::Object{{"id", "12345678"}, {"enabled", true}, {"kind", "folder"},
        {"action", "archive.create"}, {"params", Json::Object{{"format", "zip"}}},
        {"folder", Json::Object{{"path", wideToUtf8(watched.native()).value_or("")}}}};
    MT_CHECK(core.write(L"automations.json", dumpJson(Json::Object{{"triggers", Json::Array{trigger}}})));
    core.process = core.start();
    const auto until = [](auto predicate, auto wait) {
        const auto end = std::chrono::steady_clock::now() + wait;
        do {
            if (predicate()) return true;
            std::this_thread::sleep_for(30ms);
        } while (std::chrono::steady_clock::now() < end);
        return false;
    };
    MT_CHECK(until([&] { return core.call("ping").ok; }, 3s));
    std::this_thread::sleep_for(250ms);
    MT_CHECK(core.write(L"watch/first.txt", "new"));
    MT_CHECK(core.write(L"watch/second.txt", "another"));
    const auto output = watched / L"watch.zip";
    MT_CHECK(until([&] { return std::filesystem::exists(output); }, 10s));
    const auto state = [&] { const auto reply = core.call("trigger_state"); return reply.payload["12345678"]; };
    const auto started = state()["lastStart"].asInt();
    MT_CHECK(started > 0);
    std::this_thread::sleep_for(3500ms);
    MT_CHECK(state()["lastStart"].asInt() == started && state()["lastError"].asString().empty());
    MT_CHECK(!std::filesystem::exists(watched / L"older.zip"));
    MT_CHECK(core.call("pause").ok);
    std::filesystem::rename(watched, core.directory() / L"away");
    MT_CHECK(core.call("resume").ok);
    MT_CHECK(until([&] { return state()["lastError"].asString() == "auto.triggers.folder_missing"; }, 5s));
    std::filesystem::rename(core.directory() / L"away", watched);
    MT_CHECK(core.call("pause").ok && core.call("resume").ok);
    MT_CHECK(until([&] { return state()["lastError"].asString().empty(); }, 5s));
    const auto preview = core.call("trigger_preview", Json::Object{{"id", "12345678"}});
    MT_CHECK(preview.ok && preview.payload["count"].asInt() == 4);
    MT_CHECK(core.call("trigger_run", Json::Object{{"id", "12345678"}, {"count", 3}}).error == "auto.triggers.files_changed");
    MT_CHECK(core.call("pause").ok);
    MT_CHECK(core.call("trigger_run", Json::Object{{"id", "12345678"}}).error == "auto.triggers.paused");
    MT_CHECK(core.call("quit").ok);
    exited(core.process.get());
}

MT_TEST(core_trigger_runs_approved_commands_and_chains) {
    TestCore core;
    const auto folder = [&](const wchar_t* name) {
        std::filesystem::create_directory(core.directory() / name);
        return wideToUtf8((core.directory() / name).native()).value_or("");
    };
    const auto plain = folder(L"plain"), files = folder(L"files"), chain = folder(L"chain"), changed = folder(L"changed"), out = folder(L"out");
    const auto command = [&](std::string_view id, std::string_view accepts, Json::Array arguments) {
        return Json(Json::Object{{"id", id}, {"title", id}, {"accepts", accepts}, {"window", false},
            {"program", wideToUtf8((executableDir() / L"mt_test_probe.exe").native()).value_or("")}, {"arguments", std::move(arguments)}});
    };
    Json document = Json::Object{
        {"commands", Json::Array{command("user.00000001", "none", {"write", out + "\\plain.txt", "ran"}),
            command("user.00000002", "files", {"write", out + "\\files.txt", "{name}"}),
            command("user.00000004", "none", {"write", out + "\\changed.txt", "ran"})}},
        {"chains", Json::Array{Json::Object{{"id", "user.00000003"}, {"title", "Pack"}, {"accepts", "files"},
            {"steps", Json::Array{Json::Object{{"action", "archive.create"}, {"params", Json::Object{{"format", "zip"}}}}}}}}}};
    const auto read = readAutomations(document);
    MT_CHECK(read.has_value());
    Json::Array triggers;
    const auto add = [&](std::string_view id, std::string_view action, const std::string& path, std::string hash) {
        triggers.push_back(Json::Object{{"id", id}, {"enabled", true}, {"kind", "folder"}, {"action", action},
            {"commandHash", std::move(hash)}, {"folder", Json::Object{{"path", path}}}});
    };
    add("0000000a", "user.00000001", plain, commandHash(read->commands[0]));
    add("0000000b", "user.00000002", files, commandHash(read->commands[1]));
    add("0000000c", "user.00000003", chain, {});
    add("0000000d", "user.00000004", changed, commandHash(read->commands[2]));
    document["triggers"] = std::move(triggers);
    MT_CHECK(core.write(L"automations.json", dumpJson(document)));
    core.process = core.start();
    const auto until = [](auto predicate) {
        for (int i = 0; i < 400; ++i, std::this_thread::sleep_for(30ms)) if (predicate()) return true;
        return false;
    };
    MT_CHECK(until([&] { return core.call("ping").ok; }));
    std::this_thread::sleep_for(250ms);
    document["commands"].asArray()[2]["arguments"].asArray()[2] = "other";
    MT_CHECK(core.write(L"automations.json", dumpJson(document)));
    for (const auto* name : {L"plain/a.txt", L"files/b.txt", L"chain/c.txt", L"changed/d.txt"}) MT_CHECK(core.write(name, "text"));
    const auto text = [&](const wchar_t* name) {
        const auto bytes = readFile(core.directory() / L"out" / name).value_or("");
        return std::wstring(reinterpret_cast<const wchar_t*>(bytes.data()), bytes.size() / sizeof(wchar_t));
    };
    MT_CHECK(until([&] { return text(L"plain.txt") == L"ran"; }));
    MT_CHECK(until([&] { return text(L"files.txt") == L"b.txt"; }));
    MT_CHECK(until([&] { return std::filesystem::exists(core.directory() / L"chain" / L"c.zip"); }));
    until([&] { return !core.call("trigger_state").payload["0000000d"]["lastError"].asString().empty(); });
    MT_EQ(core.call("trigger_state").payload["0000000d"]["lastError"].asString(), "auto.triggers.worker");
    MT_CHECK(!std::filesystem::exists(core.directory() / L"out" / L"changed.txt"));
    const auto state = core.call("trigger_state").payload;
    for (const auto* id : {"0000000a", "0000000b", "0000000c"}) MT_EQ(state[id]["lastError"].asString(), "");
    MT_CHECK(core.call("quit").ok);
    exited(core.process.get());
}

MT_TEST(core_memory_mode_exits) {
    TestCore core;
    SECURITY_ATTRIBUTES attributes{sizeof(attributes), nullptr, TRUE};
    HANDLE read = nullptr;
    HANDLE write = nullptr;
    MT_CHECK(CreatePipe(&read, &write, &attributes, 1024));
    const WinHandle reader(read);
    WinHandle writer(write);
    MT_CHECK(SetHandleInformation(reader.get(), HANDLE_FLAG_INHERIT, 0));
    core.process = core.start(true, writer.get());
    writer.reset();
    exited(core.process.get());
    char text[128]{};
    DWORD length = 0;
    MT_CHECK(ReadFile(reader.get(), text, sizeof(text) - 1, &length, nullptr));
    const std::string_view output(text, length);
    const std::string_view key = "private_working_set_bytes=";
    MT_CHECK(output.starts_with(key));
    MT_CHECK(std::stoull(std::string(output.substr(key.size()))) > 0);
    std::cout << output;
}

MT_TEST(capture_short_click_never_requires_palette) {
    Capture capture;
    capture.begin();
    capture.release();
    capture.cancel();
    const auto work = capture.takeWork();
    MT_CHECK(!work.prewarm && !work.show && work.cancel && work.replayDown && work.replayUp);
    capture.recordReplay(true, true);
    MT_CHECK(!capture.active());
}

MT_TEST(capture_launcher_failure_passes_remaining_drag_events) {
    Capture capture;
    capture.begin();
    MT_CHECK(capture.takeWork().prewarm);
    capture.cancel();
    const auto work = capture.takeWork();
    MT_CHECK(work.cancel && work.replayDown && !work.replayUp);
    capture.confirmMenu();
    MT_CHECK(!capture.visible());
    capture.recordReplay(true, false);
    MT_CHECK(!capture.active());
}

MT_TEST(capture_show_requires_confirmation_and_preserves_early_release) {
    Capture capture;
    capture.begin();
    capture.show();
    MT_CHECK(capture.takeWork().show);
    capture.release();
    MT_CHECK(!capture.takeWork().release);
    capture.confirmMenu();
    const auto work = capture.takeWork();
    MT_CHECK(work.release && !work.replayDown && !work.replayUp);
    MT_CHECK(!capture.active());
}

MT_TEST(capture_retries_only_missing_mouse_up) {
    Capture capture;
    capture.begin();
    capture.release();
    capture.cancel();
    capture.recordReplay(true, false);
    const auto work = capture.takeWork();
    MT_CHECK(!work.replayDown && work.replayUp);
    capture.recordReplay(false, true);
    MT_CHECK(!capture.active());
}

MT_TEST(capture_lost_release_closes_a_visible_menu_without_choosing) {
    Capture capture;
    capture.begin();
    capture.show();
    capture.takeWork();
    capture.confirmMenu();
    capture.loseRelease();
    const auto work = capture.takeWork();
    MT_CHECK(work.cancel && !work.release && !work.replayDown && !work.replayUp);
    MT_CHECK(!capture.active() && !capture.held());
}

MT_TEST(capture_lost_release_before_the_menu_replays_the_click) {
    Capture capture;
    capture.begin();
    capture.loseRelease();
    const auto work = capture.takeWork();
    MT_CHECK(work.cancel && !work.release && work.replayDown && work.replayUp);
}

MT_TEST(capture_cancel_after_visible_menu_consumes_release_without_replaying) {
    Capture capture;
    capture.begin();
    capture.show();
    capture.takeWork();
    capture.confirmMenu();
    capture.cancel();
    const auto work = capture.takeWork();
    MT_CHECK(work.cancel && !work.replayDown && !work.replayUp);
    MT_CHECK(capture.active());
    capture.releaseCancelledMenu();
    MT_CHECK(!capture.active());
}
