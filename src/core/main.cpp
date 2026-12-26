#include "alarms.h"
#include "autolayout_hook.h"
#include "hotkeys.h"
#include "i18n.h"
#include "ipc.h"
#include "launch.h"
#include "log.h"
#include "modules.h"
#include "mouse_hook.h"
#include "paths.h"
#include "settings.h"
#include "process_launch.h"
#include "strings.h"
#include "system.h"
#include "time_zone.h"
#include "tool_launch.h"
#include "tray.h"
#include "triggers_runtime.h"

#include <shellapi.h>
#include <windowsx.h>
#include <wtsapi32.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <future>
#include <mutex>
#include <optional>
#include <ranges>

namespace mt::core {
namespace {

constexpr UINT pipeMessage = WM_APP + 8;
constexpr UINT focusMessage = WM_APP + 9;
constexpr auto answerTimeout = std::chrono::milliseconds(1500);
constexpr auto finishTimeout = std::chrono::milliseconds(300);
constexpr UINT_PTR paletteTimer = 1;
constexpr UINT_PTR quitTimer = 2;
constexpr UINT_PTR clipboardTimer = 4;
constexpr DWORD captureAgain = 4;
constexpr int captureAttempts = 6;
constexpr UINT_PTR memoryTimer = 3;
constexpr UINT_PTR alarmTimer = 5;
constexpr UINT_PTR awakeTimer = 6;
constexpr UINT_PTR trayTimer = 7;
constexpr UINT trayRetry = 5000;
constexpr UINT alarmBusy = 2000;
constexpr std::int64_t clockStep = 30;
constexpr std::string_view alarmTools[] = {"help.timer", "help.pomodoro", "help.reminders"};
constexpr wchar_t windowClass[] = L"MultiTool.Core";
constexpr wchar_t paletteClass[] = L"MultiTool.Palette";

struct Options {
    bool memory = false;
    std::wstring instance;
};

std::optional<Options> parseOptions() {
    int argc = 0;
    auto argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (!argv) return std::nullopt;
    const std::unique_ptr<wchar_t*, decltype(&LocalFree)> owned(argv, LocalFree);
    Options options;
    for (int i = 1; i < argc; ++i) {
        const std::wstring_view arg = argv[i];
        if (arg == L"--self-test-memory") options.memory = true;
        else if (arg == L"--test-instance" && i + 1 < argc) options.instance = argv[++i];
        else return std::nullopt;
    }
    if (!options.instance.empty() && (options.instance.size() > 40 ||
        options.instance.find_first_not_of(L"0123456789-") != std::wstring::npos ||
        !GetEnvironmentVariableW(L"MULTITOOL_DATA_DIR", nullptr, 0))) return std::nullopt;
    return options;
}

POINT cursor() {
    POINT point{};
    GetCursorPos(&point);
    return point;
}

std::int64_t unixTime() {
    return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
}

std::wstring localized(std::string_view key) { return utf8ToWide(tr(key)).value_or(L"MultiTool"); }

PipeReply ok(Json::Object payload = {}) { return {true, std::move(payload), {}}; }
PipeReply fail(std::string error) { return {false, {}, std::move(error)}; }

bool listed(const Json& entries, std::wstring_view name) {
    return std::ranges::any_of(entries.asArray(), [name](const Json& entry) {
        const auto value = utf8ToWide(entry.asString());
        return value && !value->empty() && equalsIgnoreCase(*value, name);
    });
}

bool disabled(const Json& settings, std::string_view action) {
    if (!moduleInstalled(action)) return true;
    return std::ranges::any_of(settings["disabledActions"].asArray(), [action](const Json& entry) {
        return entry.asString() == action;
    });
}

bool validFiles(const Json& files) {
    return files.isArray() && !files.asArray().empty() && std::ranges::all_of(files.asArray(), [](const Json& value) {
        const auto& path = value.asString();
        return !path.empty() && path.find('\0') == path.npos;
    });
}

bool coordinate(const Json& value) {
    return value.isInt() && std::in_range<LONG>(value.asInt());
}

struct Request {
    std::string type;
    Json payload;
    std::promise<PipeReply> reply;
};

struct PaletteSession {
    WinHandle process;
    HWND window = nullptr;
    ULONGLONG deadline = 0;
    WPARAM gesture = 0;
    POINT point{};
    bool tray = false;
    bool show = false;
    bool sentShow = false;
    bool visible = false;
};

struct FilesSession {
    WinHandle process;
    std::filesystem::path file;
};

class App {
public:
    explicit App(Options options) : options_(std::move(options)) {}
    ~App();
    int run(HINSTANCE module);

private:
    static LRESULT CALLBACK windowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
    static void CALLBACK foregroundChanged(HWINEVENTHOOK, DWORD, HWND, LONG, LONG, DWORD, DWORD);
    LRESULT message(UINT message, WPARAM wParam, LPARAM lParam);
    PipeReply enqueue(std::string_view type, const Json& payload);
    void answer();
    PipeReply request(std::string_view type, const Json& payload);
    PipeReply runAction(std::string_view action, const Json& payload);
    PipeReply openMenu(const Json& payload, bool emptyContext = false);
    PipeReply palette(PaletteRequest request, const Json* files = nullptr);
    PipeReply studio();
    PipeReply openTool(const ToolInfo& tool, const Json& payload);
    PipeReply pauseClipboard();
    PipeReply toggleAutoLayout();
    bool configureAutoLayout();
    bool refreshTray();
    void readAlarms();
    void readTriggers();
    void clockChanged();
    void waitForAlarm();
    void alarmDue();
    PipeReply keepAwake(const Json& params);
    bool setAwake(bool on, bool display, std::int64_t minutes);
    void awakeDue();
    void configureClipboard();
    void captureClipboard();
    PipeReply showTasks();
    PipeReply reload();
    const Json& config() const { return settings_.root; }
    bool interactive() const { return options_.instance.empty(); }
    std::string applySettings();
    Json::Array configureHotkeys();
    void reportHotkeys(const std::vector<HotkeyProblem>& problems);
    void configureMouse();
    void setPaused(bool value);
    void refreshForeground();
    TargetProcess learn(DWORD process);
    void learnSurroundings();
    Verdict verdict(const TargetProcess& process) const;
    void giveFocus(HANDLE process) const;
    void mousePrewarm(WPARAM id, POINT point);
    void trayMenu(POINT point);
    void nativeMenu(POINT point);
    void tickPalette();
    void cancelPalette(PaletteSession& palette);
    bool schedulePalette();
    void rawInput(HRAWINPUT input);
    void runHotkey(std::string_view action);
    void resetTaps(InputKind reason);
    void beginQuit();
    void problem(std::string_view key, std::string_view details = {}, DWORD code = 0);
    void reapChildren();

    static App* current_;
    Options options_;
    WinHandle instance_;
    HWND window_ = nullptr;
    UINT taskbarCreated_ = 0;
    UINT paletteControl_ = 0;
    HWINEVENTHOOK foregroundHook_ = nullptr;
    HWINEVENTHOOK desktopHook_ = nullptr;
    bool sessionEvents_ = false;
    bool listening_ = false;
    UINT privateFormat_ = 0;
    WinHandle capture_;
    std::wstring clipboardOwner_, clipboardFront_;
    int captureTries_ = 0;
    bool capturePending_ = false, pruned_ = false;
    HWND foreground_ = nullptr;
    TargetProcess foregroundProcess_;
    Settings settings_;
    MouseHook mouse_;
    AutoLayoutHook autoLayout_;
    Tray tray_;
    PipeServer pipe_;
    std::mutex requestMutex_;
    std::shared_ptr<Request> queued_;
    bool accepting_ = true;
    bool paused_ = false;
    bool quitting_ = false;
    bool awake_ = false;
    std::int64_t awakeUntil_ = 0;
    AlarmPlan alarms_;
    TriggerRuntime triggers_;
    std::string zone_;
    std::int64_t clockBase_ = 0;
    WinHandle alarm_;
    Hotkeys hotkeys_{
        [this](int id, const Hotkey& key) {
            return !interactive() || RegisterHotKey(window_, id, key.modifiers | MOD_NOREPEAT, key.key) != FALSE;
        },
        [this](int id) {
            if (interactive()) UnregisterHotKey(window_, id);
        }};
    PaletteSession holdPalette_;
    PaletteSession trayPalette_;
    std::vector<WinHandle> workers_;
    std::vector<FilesSession> filesPalettes_;
};

App* App::current_ = nullptr;

App::~App() {
    {
        const std::lock_guard lock(requestMutex_);
        accepting_ = false;
        if (queued_) queued_->reply.set_value(fail("core.stopping"));
        queued_.reset();
    }
    triggers_.stop();
    pipe_.stop();
    autoLayout_.stop();
    mouse_.stop();
    cancelPalette(holdPalette_);
    cancelPalette(trayPalette_);
    if (foregroundHook_) UnhookWinEvent(foregroundHook_);
    if (desktopHook_) UnhookWinEvent(desktopHook_);
    if (window_) {
        hotkeys_.clear();
        if (sessionEvents_) WTSUnRegisterSessionNotification(window_);
        tray_.clear();
        DestroyWindow(window_);
    }
    reapChildren();
    for (const auto& palette : filesPalettes_) removeStagedFile(palette.file);
    current_ = nullptr;
}

int App::run(HINSTANCE module) {
    const std::wstring name = interactive() ? pipeName() : sessionPipeName() + L".test." + options_.instance;
    const auto mutexName = L"Local\\MultiTool.Core." + name.substr(name.find_last_of(L'\\') + 1);
    const HANDLE instance = CreateMutexW(nullptr, FALSE, mutexName.c_str());
    const DWORD mutexError = GetLastError();
    instance_.reset(instance);
    if (!instance_) return 1;
    if (mutexError == ERROR_ALREADY_EXISTS) {
        if (!options_.memory) return 0;
        const auto reply = pipeRequest("status", Json::Object{}, pipeTimeout, name);
        const auto& bytes = reply.payload["privateWorkingSetBytes"];
        consoleOutput(bytes.isInt() ? "private_working_set_bytes=" + std::to_string(bytes.asInt()) + "\n" : "core.memory_unavailable\n");
        return bytes.isInt() ? 0 : 1;
    }
    current_ = this;
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    taskbarCreated_ = RegisterWindowMessageW(L"TaskbarCreated");
    privateFormat_ = RegisterClipboardFormatW(L"ExcludeClipboardContentFromMonitorProcessing");
    paletteControl_ = RegisterWindowMessageW(L"MultiTool.Palette.Control");
    WNDCLASSW windowType{};
    windowType.lpfnWndProc = windowProc;
    windowType.hInstance = module;
    windowType.lpszClassName = windowClass;
    if (!RegisterClassW(&windowType)) return 1;
    window_ = CreateWindowExW(WS_EX_TOOLWINDOW, windowClass, L"MultiTool", WS_POPUP, 0, 0, 0, 0,
        nullptr, nullptr, module, nullptr);
    if (!window_) return 1;
    reload();
    sessionEvents_ = WTSRegisterSessionNotification(window_, NOTIFY_FOR_THIS_SESSION) != FALSE;
    if (!sessionEvents_) logEvent("core.session_events_unavailable", GetLastError());
    if (interactive()) {
        refreshForeground();
        foregroundHook_ = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr,
            foregroundChanged, 0, 0, WINEVENT_OUTOFCONTEXT);
        if (!foregroundHook_) problem("error.core.input", {}, GetLastError());
        desktopHook_ = SetWinEventHook(EVENT_SYSTEM_DESKTOPSWITCH, EVENT_SYSTEM_DESKTOPSWITCH, nullptr,
            foregroundChanged, 0, 0, WINEVENT_OUTOFCONTEXT);
        if (!desktopHook_) logEvent("core.session_events_unavailable", GetLastError());
        const RAWINPUTDEVICE devices[] = {{1, 6, RIDEV_INPUTSINK, window_}, {1, 2, RIDEV_INPUTSINK, window_}};
        if (!RegisterRawInputDevices(devices, static_cast<UINT>(std::size(devices)), sizeof(RAWINPUTDEVICE))) {
            problem("error.core.input", {}, GetLastError());
        }
        mouse_.start(window_);
    }
    std::string error;
    if (!pipe_.start([this](std::string_view type, const Json& payload) { return enqueue(type, payload); }, &error, name)) {
        problem("error.core.pipe", error);
        return 1;
    }
    if (options_.memory && !SetTimer(window_, memoryTimer, 750, nullptr)) return 1;
    MSG msg{};
    BOOL received = 0;
    while ((received = GetMessageW(&msg, nullptr, 0, 0)) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return received < 0 ? 1 : static_cast<int>(msg.wParam);
}

LRESULT CALLBACK App::windowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    if (current_ && current_->window_ == window) {
        try {
            return current_->message(message, wParam, lParam);
        } catch (...) {
            if (message == mousePrewarmMessage || message == mouseShowMessage) current_->mouse_.result(wParam, false);
            OutputDebugStringW(L"MultiTool: core.window_handler_failed\n");
        }
    }
    return DefWindowProcW(window, message, wParam, lParam);
}

void CALLBACK App::foregroundChanged(HWINEVENTHOOK, DWORD, HWND, LONG, LONG, DWORD, DWORD) {
    if (current_) PostMessageW(current_->window_, focusMessage, 0, 0);
}

LRESULT App::message(UINT message, WPARAM wParam, LPARAM lParam) {
    if (message == taskbarCreated_ || message == WM_SETTINGCHANGE || message == WM_THEMECHANGED || message == WM_DPICHANGED) {
        if (message == WM_SETTINGCHANGE) {
            clockChanged();
            triggers_.zoneChanged();
        }
        refreshTray();
        return 0;
    }
    switch (message) {
    case pipeMessage: answer(); return 0;
    case typingMessage: autoLayout_.dispatch(wParam, lParam); return 0;
    case typingProbeMessage: autoLayout_.probe(wParam, lParam); return 0;
    case TriggerRuntime::message: triggers_.tick(); return 0;
    case WM_DEVICECHANGE: triggers_.device(wParam, lParam); return TRUE;
    case focusMessage:
        resetTaps(InputKind::Focus);
        refreshForeground();
        learnSurroundings();
        return 0;
    case WM_WTSSESSION_CHANGE: resetTaps(InputKind::Focus); autoLayout_.mouse(); return 0;
    case mouseTargetMessage: learn(static_cast<DWORD>(wParam)); return 0;
    case mousePrewarmMessage: mousePrewarm(wParam, unpackPoint(lParam)); return 0;
    case mouseShowMessage:
        if (holdPalette_.gesture == wParam) {
            holdPalette_.show = true;
            tickPalette();
        } else mouse_.result(wParam, false);
        return 0;
    case mouseReleaseMessage:
        if (holdPalette_.gesture == wParam && holdPalette_.window) {
            const auto release = releaseMessage(lParam);
            if (!PostMessageW(holdPalette_.window, paletteControl_, release.command, release.point)) {
                problem("error.core.palette", {}, GetLastError());
            }
            holdPalette_ = {};
        }
        return 0;
    case mouseCancelMessage:
        if (holdPalette_.gesture == wParam) cancelPalette(holdPalette_);
        return 0;
    case mouseErrorMessage:
        problem(wParam ? "error.core.replay" : "error.core.input", {}, static_cast<DWORD>(lParam));
        return 0;
    case trayMessage:
        if (LOWORD(lParam) == WM_CONTEXTMENU) {
            POINT point{GET_X_LPARAM(wParam), GET_Y_LPARAM(wParam)};
            if (point.x == -1 && point.y == -1) point = cursor();
            trayMenu(point);
        } else if (LOWORD(lParam) == NIN_SELECT || LOWORD(lParam) == NIN_KEYSELECT) {
            const auto reply = palette({config()["menu"]["styleTray"].asString(), cursor()});
            if (!reply.ok) problem("error.core.palette", reply.error);
        }
        return 0;
    case WM_CLIPBOARDUPDATE:
        clipboardOwner_ = windowProgram(GetClipboardOwner());
        clipboardFront_ = windowProgram(GetForegroundWindow());
        captureTries_ = 0;
        capturePending_ = true;
        SetTimer(window_, clipboardTimer, 120, nullptr);
        return 0;
    case WM_HOTKEY:
        if (!paused_) {
            if (const auto action = hotkeys_.action(static_cast<int>(wParam))) runHotkey(std::string(*action));
        }
        return 0;
    case WM_INPUT:
        rawInput(reinterpret_cast<HRAWINPUT>(lParam));
        return DefWindowProcW(window_, message, wParam, lParam);
    case WM_TIMER:
        if (wParam == typingTimer) autoLayout_.timer();
        if (wParam == paletteTimer) tickPalette();
        if (wParam == quitTimer) PostQuitMessage(0);
        if (wParam == clipboardTimer) captureClipboard();
        if (wParam == alarmTimer) alarmDue();
        if (wParam == TriggerRuntime::timer) triggers_.tick();
        if (wParam == awakeTimer) awakeDue();
        if (wParam == trayTimer) refreshTray();
        if (wParam == memoryTimer) {
            const auto bytes = privateWorkingSet();
            consoleOutput(bytes ? "private_working_set_bytes=" + std::to_string(*bytes) + "\n" : "core.memory_unavailable\n");
            PostQuitMessage(bytes ? 0 : 1);
        }
        return 0;
    case WM_TIMECHANGE:
        clockChanged();
        triggers_.tick(true);
        if (awakeUntil_) awakeDue();
        return 0;
    case WM_POWERBROADCAST:
        if (wParam == PBT_APMRESUMEAUTOMATIC) {
            triggers_.tick();
            waitForAlarm();
            if (awakeUntil_) awakeDue();
        }
        return TRUE;
    case WM_CLOSE: beginQuit(); return 0;
    case WM_ENDSESSION:
        if (wParam) PostQuitMessage(0);
        return 0;
    default: return DefWindowProcW(window_, message, wParam, lParam);
    }
}

PipeReply App::enqueue(std::string_view type, const Json& payload) {
    auto work = std::make_shared<Request>(std::string(type), payload);
    auto reply = work->reply.get_future();
    {
        const std::lock_guard lock(requestMutex_);
        if (!accepting_) return fail("core.stopping");
        if (queued_) return fail("core.busy");
        queued_ = work;
        if (!PostMessageW(window_, pipeMessage, 0, 0)) {
            queued_.reset();
            return fail("core.dispatch_failed");
        }
    }
    if (reply.wait_for(answerTimeout) != std::future_status::ready) {
        {
            const std::lock_guard lock(requestMutex_);
            if (queued_ == work) {
                queued_.reset();
                return fail("core.timeout");
            }
        }
        if (reply.wait_for(finishTimeout) != std::future_status::ready) return fail("core.still_running");
    }
    return reply.get();
}

void App::answer() {
    std::shared_ptr<Request> work;
    {
        const std::lock_guard lock(requestMutex_);
        if (!queued_) return;
        work = std::move(queued_);
        if (work->type != "settings_changed" && !pipe_.clientConnected()) {
            work->reply.set_value(fail("core.abandoned"));
            return;
        }
    }
    try {
        work->reply.set_value(request(work->type, work->payload));
    } catch (...) {
        work->reply.set_value(fail("pipe.handler_failed"));
    }
}

PipeReply App::request(std::string_view type, const Json& payload) {
    if (type == "ping") return ok({{"pid", GetCurrentProcessId()}});
    if (type == "status") {
        reapChildren();
        const auto bytes = privateWorkingSet();
        return ok({{"pid", GetCurrentProcessId()}, {"paused", paused_}, {"hookInstalled", mouse_.installed()},
            {"privateWorkingSetBytes", bytes ? Json(*bytes) : Json()}, {"language", config()["language"]},
            {"activeJobs", workers_.size()}, {"awake", awake_}, {"awakeUntil", awakeUntil_}, {"nextAlarm", alarms_.next()}});
    }
    if (quitting_) return fail("core.stopping");
    if (type == "show_menu") return openMenu(payload);
    if (type == "open_settings") return studio();
    if (type == "settings_changed") return reload();
    if (type == "automations_changed") { readTriggers(); return ok(); }
    if (type == "trigger_state" || type == "trigger_preview" || type == "trigger_run") return triggers_.request(type, payload);
    if (type == "trigger_result") { triggers_.report(payload); return ok(); }
    if (type == "alarms_changed") {
        alarms_.reset();
        readAlarms();
        return ok({{"next", alarms_.next()}});
    }
    if (type == "alarm_state") return ok({{"ready", tray_.added()}, {"shown", alarms_.shown()}, {"attempt", alarms_.tries()}});
    if (type == "pause" || type == "resume") {
        setPaused(type == "pause");
        return ok({{"paused", paused_}});
    }
    if (type == "notify") {
        const auto& heading = payload["title"];
        const Json& body = payload.find("message") ? payload["message"] : payload["body"];
        if ((!heading.isNull() && !heading.isString()) || !body.isString() || body.asString().empty()) return fail("core.invalid_payload");
        const auto title = heading.asString().empty() ? std::optional<std::wstring>(L"MultiTool") : utf8ToWide(heading.asString());
        const auto text = utf8ToWide(body.asString());
        if (!title || !text || title->find(L'\0') != title->npos || text->find(L'\0') != text->npos) return fail("core.invalid_payload");
        if (alarms_.allShown(payload["alarms"])) return ok();
        const auto show = [&] { return tray_.notify(*title, *text, payload["error"].asBool()); };
        if (!show() && !(refreshTray() && show())) return fail("core.notification_unavailable");
        if (payload["alarms"].isArray()) {
            alarms_.addShown(payload["alarms"]);
            readAlarms();
        }
        return ok();
    }
    if (type == "quit") { beginQuit(); return ok(); }
    if (type == "run_action") return runAction(payload["action"].asString(), payload);
    return fail("pipe.unknown_type");
}

PipeReply App::runAction(std::string_view action, const Json& payload) {
    if (action.empty() || disabled(config(), action)) return fail("error.action.unknown");
    if (action == "auto.notice" && !payload["trigger"].asString().empty()) {
        const auto body = utf8ToWide(payload["params"]["message"].asString());
        if (!body || body->empty() || body->find(L'\0') != body->npos) return fail("auto.triggers.params");
        return interactive() && tray_.notify(L"MultiTool", *body) ? ok() : fail("core.notification_unavailable");
    }
    if (action == "core.show_menu" || action == "tray.actions") return openMenu(payload, action == "tray.actions");
    if (action == "core.open_settings" || action == "app.settings") return studio();
    if (action == "app.tasks") return showTasks();
    if (action == "core.pause" || action == "core.resume" || action == "app.pause" || action == "app.resume") {
        setPaused(action == "core.pause" || action == "app.pause");
        return ok({{"paused", paused_}});
    }
    if (action == "core.status") return request("status", payload);
    if (action == "core.quit" || action == "app.quit") { beginQuit(); return ok(); }
    if (action == "system.awake") return keepAwake(payload["params"]);
    if (action == "text.autolayout") return toggleAutoLayout();
    if (const auto* tool = findToolWindow(action)) return openTool(*tool, payload);
    if (action.starts_with("text.") || (action.starts_with("user.") && payload["files"].isNull())) {
        refreshForeground();
        if (listed(config()["text"]["exclude"], foregroundProcess_.name)) return fail("error.action.context");
        return palette({config()["menu"]["styleClick"].asString(), cursor(), foreground_, false, false, action});
    }
    if (action == "clip.pause") return pauseClipboard();
    if (isToolAction(action)) {
        std::string error;
        auto process = launchTool(action, payload["params"], 0, &error);
        if (!process) return fail(error);
        giveFocus(process.get());
        return ok({{"pid", GetProcessId(process.get())}});
    }
    constexpr std::string_view fileActions[] = {"file.", "archive.", "pdf.", "image.", "video.", "audio.", "media.", "user."};
    if (std::ranges::none_of(fileActions, [&](std::string_view group) { return action.starts_with(group); })) return fail("error.action.unknown");
    const auto& files = payload["files"];
    const auto& params = payload["params"];
    if (!validFiles(files) || (!params.isNull() && !params.isObject())) return fail("core.invalid_payload");
    std::string error;
    reapChildren();
    auto process = launchWorker(Json::Object{{"action", action}, {"files", files},
        {"params", params.isNull() ? Json::Object{} : params}}, &error);
    if (!process) return fail(error);
    const DWORD pid = GetProcessId(process.get());
    workers_.push_back(std::move(process));
    return ok({{"pid", pid}});
}

PipeReply App::toggleAutoLayout() {
    const bool enabled = !config()["text"]["autoLayout"].asBool();
    std::string error;
    if (!settings_.update([enabled](Json& root) { root["text"]["autoLayout"] = enabled; }, &error)) return fail(error);
    if (!configureAutoLayout()) return fail("studio.autolayout.unavailable");
    if (interactive()) tray_.notify(L"MultiTool", localized(enabled ? "studio.autolayout.on" : "studio.autolayout.off"));
    return ok({{"enabled", enabled}});
}

bool App::configureAutoLayout() {
    const auto& text = config()["text"];
    const bool enabled = interactive() && !options_.memory && !paused_ && text["autoLayout"].asBool() &&
        !disabled(config(), "text.autolayout");
    std::vector<std::wstring> excluded;
    if (enabled) {
        for (const auto key : {"exclude", "autoExclude"}) {
            for (const auto& value : text[key].asArray()) {
                if (auto name = utf8ToWide(value.asString()); name && !name->empty()) excluded.push_back(std::move(*name));
            }
        }
    }
    return autoLayout_.configure(window_, enabled, std::move(excluded), parseHotkey(config()["hotkeys"]["text.layout"].asString()));
}

PipeReply App::pauseClipboard() {
    const auto& clipboard = config()["clipboard"];
    if (!clipboard["enabled"].asBool()) {
        if (interactive()) tray_.notify(L"MultiTool", localized("clip.off"), false);
        return ok({{"enabled", false}});
    }
    const bool pause = !clipboard["paused"].asBool();
    std::string error;
    if (!settings_.update([pause](Json& root) { root["clipboard"]["paused"] = pause; }, &error)) return fail(error);
    configureClipboard();
    if (interactive()) tray_.notify(L"MultiTool", localized(pause ? "clip.paused" : "clip.resumed"), false);
    return ok({{"paused", pause}});
}

bool App::refreshTray() {
    if (!interactive()) return false;
    const bool added = tray_.refresh(window_, paused_);
    if (added) {
        KillTimer(window_, trayTimer);
        waitForAlarm();
    } else SetTimer(window_, trayTimer, trayRetry, nullptr);
    return added;
}

void App::readTriggers() {
    const auto name = interactive() ? pipeName() : sessionPipeName() + L".test." + options_.instance;
    triggers_.configure(window_, !paused_ && !quitting_ && !disabled(config(), "auto.triggers"), config(), name,
        [this](std::string_view id, const Json& payload) { return runAction(id, payload); },
        [this](std::string_view key, std::string_view title) { problem(key, title); });
}

void App::readAlarms() {
    const auto file = dataDir() / L"alarms.json";
    FileReadStatus status = FileReadStatus::Missing;
    std::optional<std::string> bytes;
    if (std::ranges::any_of(alarmTools, [](std::string_view id) { return moduleInstalled(id); })) bytes = readFile(file, nullptr, &status);
    zone_ = zoneMark();
    clockBase_ = unixTime() - static_cast<std::int64_t>(GetTickCount64() / 1000);
    if (bytes) {
        const auto root = parseJson(*bytes);
        if (root && (*root)["alarms"].isArray()) alarms_.read(*root, zone_);
        else alarms_.damaged();
    } else if (status == FileReadStatus::Missing) alarms_.clear();
    else if (alarms_.unreadable()) logEvent("core.alarms_unreadable", ERROR_READ_FAULT);
    waitForAlarm();
}

void App::clockChanged() {
    const auto base = unixTime() - static_cast<std::int64_t>(GetTickCount64() / 1000);
    const bool moved = std::abs(base - clockBase_) > clockStep;
    if (moved || zoneMark() != zone_) {
        alarms_.reset();
        readAlarms();
        if (moved) alarms_.clockMoved();
    }
    waitForAlarm();
}

void App::waitForAlarm() {
    if (const auto delay = alarms_.delay(unixTime(), GetTickCount64())) SetTimer(window_, alarmTimer, delay, nullptr);
    else KillTimer(window_, alarmTimer);
}

void App::alarmDue() {
    const auto step = alarms_.step(unixTime(), GetTickCount64());
    if (step == AlarmPlan::Step::Read) return readAlarms();
    if (step == AlarmPlan::Step::Run) {
        if (interactive()) {
            if (!tray_.added() && !refreshTray()) {
                SetTimer(window_, alarmTimer, trayRetry, nullptr);
                return;
            }
            if (alarm_ && WaitForSingleObject(alarm_.get(), 0) == WAIT_TIMEOUT) {
                SetTimer(window_, alarmTimer, alarmBusy, nullptr);
                return;
            }
            std::string error;
            alarm_ = launchProcess(executableDir() / L"mt-tools.exe", {L"--alarm"}, &error);
            if (!alarm_ && !alarms_.tries()) logEvent("core.alarm_failed", GetLastError());
        }
        alarms_.launched(unixTime(), GetTickCount64());
    }
    waitForAlarm();
}

PipeReply App::keepAwake(const Json& params) {
    const auto& on = params["on"];
    const auto& minutes = params["minutes"];
    const auto& display = params["display"];
    if ((!params.isNull() && !params.isObject()) || (!on.isNull() && !on.isBool()) || (!display.isNull() && !display.isBool()) ||
        (!minutes.isNull() && (!minutes.isInt() || minutes.asInt() < 0 || minutes.asInt() > 7 * 24 * 60))) return fail("core.invalid_payload");
    if (!setAwake(on.asBool(!awake_), display.asBool(true), minutes.asInt())) return fail("core.awake_failed");
    if (interactive()) tray_.notify(L"MultiTool", localized(awake_ ? "core.awake_on" : "core.awake_off"));
    return ok({{"awake", awake_}, {"awakeUntil", awakeUntil_}});
}

bool App::setAwake(bool on, bool display, std::int64_t minutes) {
    const EXECUTION_STATE state = ES_CONTINUOUS | (on ? ES_SYSTEM_REQUIRED | (display ? ES_DISPLAY_REQUIRED : 0) : 0);
    if (!SetThreadExecutionState(state)) return false;
    awake_ = on;
    awakeUntil_ = on && minutes ? unixTime() + minutes * 60 : 0;
    if (awakeUntil_) SetTimer(window_, awakeTimer, timerDelay(awakeUntil_, unixTime()), nullptr);
    else KillTimer(window_, awakeTimer);
    return true;
}

void App::awakeDue() {
    if (awakeUntil_ > unixTime()) SetTimer(window_, awakeTimer, timerDelay(awakeUntil_, unixTime()), nullptr);
    else if (setAwake(false, false, 0) && interactive()) tray_.notify(L"MultiTool", localized("core.awake_off"));
}

void App::configureClipboard() {
    const auto& clipboard = config()["clipboard"];
    const bool wanted = interactive() && !paused_ && moduleInstalled("clip.history") && clipboard["enabled"].asBool() && !clipboard["paused"].asBool();
    std::error_code missing;
    if (interactive() && !std::exchange(pruned_, true) && moduleInstalled("clip.history") && std::filesystem::exists(localDataDir() / L"clipboard" / L"index.bin", missing))
        launchTool("clip.prune", Json(), 0, nullptr);
    if (wanted == listening_) return;
    if (wanted) listening_ = AddClipboardFormatListener(window_) != FALSE;
    else {
        RemoveClipboardFormatListener(window_);
        KillTimer(window_, clipboardTimer);
        listening_ = false;
    }
    if (wanted && !listening_) logEvent("core.clipboard_unavailable", GetLastError());
}

void App::captureClipboard() {
    if (capture_) {
        if (WaitForSingleObject(capture_.get(), 0) == WAIT_TIMEOUT) return;
        DWORD code = 0;
        GetExitCodeProcess(capture_.get(), &code);
        capture_.reset();
        if (!capturePending_ && code == captureAgain) {
            if (++captureTries_ < captureAttempts) capturePending_ = true;
            else logEvent("core.clipboard_unavailable", ERROR_BUSY);
        }
    }
    const bool wanted = capturePending_ && listening_ && !IsClipboardFormatAvailable(privateFormat_);
    capturePending_ = false;
    if (wanted) {
        std::string error;
        const auto text = [](const std::wstring& value) { return wideToUtf8(value).value_or(""); };
        capture_ = launchTool("clip.capture", Json::Object{{"owner", text(clipboardOwner_)}, {"front", text(clipboardFront_)},
            {"sequence", std::to_string(GetClipboardSequenceNumber())}}, 0, &error);
        if (!capture_) logEvent("core.clipboard_unavailable", GetLastError());
    }
    if (!capture_) KillTimer(window_, clipboardTimer);
}

PipeReply App::openMenu(const Json& payload, bool emptyContext) {
    POINT point = cursor();
    if (payload.find("x") || payload.find("y")) {
        if (!coordinate(payload["x"]) || !coordinate(payload["y"])) return fail("core.invalid_payload");
        point = {static_cast<LONG>(payload["x"].asInt()), static_cast<LONG>(payload["y"].asInt())};
    }
    const auto* files = payload.find("files");
    if (files && !validFiles(*files)) return fail("core.invalid_payload");
    const auto& style = config()["menu"][emptyContext ? "styleTray" : "styleClick"].asString();
    return palette({style, point, emptyContext ? nullptr : GetForegroundWindow()}, files);
}

PipeReply App::palette(PaletteRequest request, const Json* files) {
    std::string error;
    reapChildren();
    if (files) {
        request.files = stageFiles(*files, &error);
        if (request.files.empty()) return fail(error);
    }
    auto process = launchPalette(request, &error);
    if (!process) {
        removeStagedFile(request.files);
        return fail(error);
    }
    giveFocus(process.get());
    const DWORD pid = GetProcessId(process.get());
    if (files) filesPalettes_.push_back({std::move(process), std::move(request.files)});
    return ok({{"pid", pid}});
}

PipeReply App::openTool(const ToolInfo& tool, const Json& payload) {
    const auto& files = payload["files"];
    const auto& params = payload["params"];
    if ((!files.isNull() && !validFiles(files)) || (!params.isNull() && !params.isObject())) return fail("core.invalid_payload");
    if (!moduleInstalled(tool.id)) return fail("error.action.unknown");
    refreshForeground();
    ToolTarget target{{}, payload["text"].asString(), foreground_};
    for (const auto& file : files.asArray()) target.files.push_back(utf8ToWide(file.asString()).value_or(L""));
    const bool given = !target.files.empty() || !target.text.empty() || !params.isNull();
    if (tool.context != ContextKind::None && !given) {
        if (tool.context == ContextKind::Text && listed(config()["text"]["exclude"], foregroundProcess_.name)) return fail("error.action.context");
        return palette({config()["menu"]["styleClick"].asString(), cursor(), foreground_, false, false, tool.id});
    }
    std::string error;
    const auto process = launchTool(tool.id, params, 0, &error, target);
    if (!process) return fail(error);
    if (tool.window) giveFocus(process.get());
    return ok({{"pid", GetProcessId(process.get())}});
}

PipeReply App::studio() {
    std::string error;
    auto process = launchStudio(&error);
    if (!process) return fail(error);
    giveFocus(process.get());
    return ok({{"pid", GetProcessId(process.get())}});
}

PipeReply App::showTasks() {
    reapChildren();
    for (const auto& process : workers_) {
        if (const HWND window = processWindow(GetProcessId(process.get()))) {
            ShowWindowAsync(window, SW_SHOWNORMAL);
            SetForegroundWindow(window);
            return ok();
        }
    }
    return fail("core.tasks_unavailable");
}

PipeReply App::reload() {
    reloadModules();
    settings_ = Settings::load();
    std::string error;
    if (!setLanguage(config()["language"].asString(), &error)) problem("error.core.settings", error);
    refreshTray();
    auto failed = configureHotkeys();
    configureMouse();
    configureClipboard();
    const bool layoutReady = configureAutoLayout();
    if (!layoutReady) problem("studio.autolayout.unavailable");
    readAlarms();
    readTriggers();
    if (awake_ && !moduleInstalled("system.awake")) setAwake(false, false, 0);
    error = applySettings();
    if (error.empty() && !layoutReady) error = "studio.autolayout.unavailable";
    if (error.empty() && !failed.empty()) error = "core.hotkeys_failed";
    return {error.empty(), Json::Object{{"failedHotkeys", std::move(failed)}}, error};
}

std::string App::applySettings() {
    if (!settings_.loadErrorKey.empty()) {
        problem(settings_.loadErrorKey, settings_.loadErrorDetail);
        return settings_.loadErrorKey;
    }
    if (!interactive() || options_.memory) return {};
    const DWORD autostart = setAutostart(config()["autostart"].asBool(), executableDir() / L"mt-core.exe");
    if (autostart == ERROR_SUCCESS) return {};
    problem("error.core.autostart", {}, autostart);
    return "core.autostart_failed (" + std::to_string(autostart) + ")";
}

Json::Array App::configureHotkeys() {
    const auto interval = static_cast<unsigned>(std::clamp<std::int64_t>(config()["doubleTapMs"].asInt(300), 200, 500));
    Json::Object keys;
    for (const auto& [action, key] : config()["hotkeys"].asObject()) if (moduleInstalled(action)) keys.emplace_back(action, key);
    const auto problems = hotkeys_.configure(Json(std::move(keys)), interval);
    reportHotkeys(problems);
    Json::Array failed;
    for (const auto& item : problems) failed.emplace_back(item.action);
    return failed;
}

void App::reportHotkeys(const std::vector<HotkeyProblem>& problems) {
    for (const auto& item : problems) {
        if (item.invalid) problem(item.kept ? "error.core.hotkey_invalid" : "error.core.hotkey_invalid_off", item.action);
        else problem(item.kept ? "error.core.hotkey_conflict" : "error.core.hotkey_conflict_off", item.action);
    }
}

void App::configureMouse() {
    if (!interactive()) return;
    const auto& g = config()["gesture"];
    MouseButton button = MouseButton::None;
    const auto& configured = g["button"].asString();
    if (g["enabled"].asBool(true) && !paused_) {
        if (configured == "middle") button = MouseButton::Middle;
        if (configured == "x1") button = MouseButton::X1;
        if (configured == "x2") button = MouseButton::X2;
    }
    mouse_.configure(button, static_cast<unsigned>(std::clamp(g["holdMs"].asInt(180), 100LL, 500LL)),
        static_cast<unsigned>(std::clamp(g["moveTolerance"].asInt(6), 2LL, 20LL)));
    mouse_.forget();
    learn(GetCurrentProcessId());
    learn(windowProcess(GetShellWindow()));
    learnSurroundings();
}

void App::setPaused(bool value) {
    if (paused_ == value) return;
    paused_ = value;
    resetTaps(InputKind::Focus);
    reportHotkeys(hotkeys_.setPaused(paused_));
    configureMouse();
    configureClipboard();
    if (!configureAutoLayout()) problem("studio.autolayout.unavailable");
    refreshTray();
    readTriggers();
}

void App::refreshForeground() {
    const HWND window = GetForegroundWindow();
    if (foreground_ == window) return;
    foreground_ = window;
    resetTaps(InputKind::Focus);
    foregroundProcess_ = inspectProcess(windowProcess(window));
}

Verdict App::verdict(const TargetProcess& process) const {
    const auto& gesture = config()["gesture"];
    if (!process.acceptsReplay || equalsIgnoreCase(process.name, L"mt-palette.exe") ||
        listed(gesture["exclude"], process.name)) return Verdict::Excluded;
    return listed(gesture["instantIn"], process.name) ? Verdict::Instant : Verdict::Allowed;
}

TargetProcess App::learn(DWORD process) {
    auto target = inspectProcess(process);
    mouse_.learn(process, verdict(target));
    return target;
}

void App::learnSurroundings() {
    if (!interactive()) return;
    learn(windowProcess(GetForegroundWindow()));
    learn(pointerTarget(cursor()).process);
}

void App::giveFocus(HANDLE process) const {
    if (interactive()) grantForeground(process);
}

void App::mousePrewarm(WPARAM id, POINT point) {
    cancelPalette(holdPalette_);
    const auto target = pointerTarget(point);
    const auto decision = verdict(learn(target.process));
    if (paused_ || quitting_ || !target.window || decision == Verdict::Excluded || !paletteControl_) {
        mouse_.result(id, false);
        return;
    }
    mouse_.accept(id, decision == Verdict::Instant);
    std::string error;
    auto paletteProcess = launchPalette({config()["menu"]["styleHold"].asString(), point, target.window, true}, &error);
    if (!paletteProcess) {
        mouse_.result(id, false);
        problem("error.core.palette", error);
        return;
    }
    holdPalette_ = {std::move(paletteProcess), nullptr, GetTickCount64() + 1200, id, point};
    if (!schedulePalette()) {
        mouse_.result(id, false);
        cancelPalette(holdPalette_);
    }
}

void App::trayMenu(POINT point) {
    cancelPalette(trayPalette_);
    std::string error;
    auto process = launchPalette({config()["menu"]["styleTray"].asString(), point, nullptr, false, true}, &error);
    if (!process) {
        nativeMenu(point);
        return;
    }
    giveFocus(process.get());
    trayPalette_ = {std::move(process), nullptr, GetTickCount64() + 800, 0, point, true};
    if (!schedulePalette()) {
        cancelPalette(trayPalette_);
        nativeMenu(point);
    }
}

void App::nativeMenu(POINT point) {
    reapChildren();
    PipeReply reply = ok();
    std::optional<bool> autoLayout;
    if (moduleInstalled("text.autolayout") && !disabled(config(), "text.autolayout")) autoLayout = config()["text"]["autoLayout"].asBool();
    switch (tray_.popup(point, paused_, !workers_.empty(), autoLayout)) {
    case TrayChoice::Actions: reply = palette({config()["menu"]["styleTray"].asString(), point}); break;
    case TrayChoice::Pause: setPaused(!paused_); break;
    case TrayChoice::Tasks: reply = showTasks(); break;
    case TrayChoice::AutoLayout: reply = toggleAutoLayout(); break;
    case TrayChoice::Settings: reply = studio(); break;
    case TrayChoice::Quit: beginQuit(); break;
    default: break;
    }
    if (!reply.ok) problem("error.core.launch", reply.error);
}

bool App::schedulePalette() { return SetTimer(window_, paletteTimer, 10, nullptr) != 0; }

void App::cancelPalette(PaletteSession& palette) {
    if (!palette.process) return;
    if (!palette.visible) TerminateProcess(palette.process.get(), 0);
    else if (palette.gesture && palette.window) PostMessageW(palette.window, paletteControl_, 2, 0);
    palette = {};
}

void App::tickPalette() {
    std::optional<POINT> fallback;
    for (auto* palette : {&holdPalette_, &trayPalette_}) {
        if (!palette->process || palette->visible) continue;
        if (WaitForSingleObject(palette->process.get(), 0) != WAIT_TIMEOUT || GetTickCount64() >= palette->deadline) {
            if (palette->tray) fallback = palette->point;
            else mouse_.result(palette->gesture, false);
            cancelPalette(*palette);
            continue;
        }
        if (!palette->window || !IsWindow(palette->window)) {
            palette->window = processWindow(GetProcessId(palette->process.get()), paletteClass);
        }
        if (!palette->window) continue;
        if (palette->show && !palette->sentShow) {
            palette->sentShow = PostMessageW(palette->window, paletteControl_, 0, 0) != FALSE;
        }
        if ((palette->tray || palette->sentShow) && IsWindowVisible(palette->window)) {
            palette->visible = true;
            if (palette->tray) *palette = {};
            else mouse_.result(palette->gesture, true);
        }
    }
    if ((!holdPalette_.process || holdPalette_.visible) && !trayPalette_.process) KillTimer(window_, paletteTimer);
    if (fallback && !quitting_) nativeMenu(*fallback);
}

void App::rawInput(HRAWINPUT input) {
    RAWINPUT raw{};
    UINT size = sizeof(raw);
    if (GetRawInputData(input, RID_INPUT, &raw, &size, sizeof(RAWINPUTHEADER)) == UINT(-1)) return;
    if (raw.header.dwType == RIM_TYPEMOUSE) {
        if (raw.data.mouse.usButtonFlags) {
            resetTaps(InputKind::Mouse);
            autoLayout_.mouse();
        }
        mouse_.monitorRawInput();
        return;
    }
    if (raw.header.dwType != RIM_TYPEKEYBOARD) return;
    refreshForeground();
    const auto& keyboard = raw.data.keyboard;
    unsigned key = keyboard.VKey;
    if (key == VK_CONTROL) key = (keyboard.Flags & RI_KEY_E0) ? VK_RCONTROL : VK_LCONTROL;
    if (key == VK_MENU) key = (keyboard.Flags & RI_KEY_E0) ? VK_RMENU : VK_LMENU;
    if (key == VK_SHIFT) key = MapVirtualKeyW(keyboard.MakeCode, MAPVK_VSC_TO_VK_EX);
    const InputEvent event{(keyboard.Flags & RI_KEY_BREAK) ? InputKind::KeyUp : InputKind::KeyDown, key, GetTickCount64()};
    for (const auto& action : hotkeys_.onEvent(event)) runHotkey(action);
}

void App::runHotkey(std::string_view action) {
    if (action == "text.layout" && autoLayout_.undoHotkey()) return;
    const auto reply = action == "menu" ? openMenu(Json::Object{}) : runAction(action, Json::Object{});
    if (!reply.ok && reply.error != "error.action.context") problem("error.core.launch", reply.error);
}

void App::resetTaps(InputKind reason) {
    hotkeys_.onEvent({reason});
}

void App::beginQuit() {
    if (quitting_) return;
    quitting_ = true;
    setPaused(true);
    EndMenu();
    if (!SetTimer(window_, quitTimer, 100, nullptr)) PostQuitMessage(0);
}

void App::problem(std::string_view key, std::string_view detail, DWORD code) {
    auto message = localized(key);
    if (!detail.empty()) message += L"\n" + utf8ToWide(detail).value_or(L"");
    if (code) message += L" (" + std::to_wstring(code) + L")";
    if (interactive()) tray_.notify(L"MultiTool", message, true);
    logEvent(key, code);
}

void App::reapChildren() {
    std::erase_if(workers_, [](const WinHandle& process) { return WaitForSingleObject(process.get(), 0) != WAIT_TIMEOUT; });
    std::erase_if(filesPalettes_, [](const FilesSession& palette) {
        if (WaitForSingleObject(palette.process.get(), 0) == WAIT_TIMEOUT) return false;
        removeStagedFile(palette.file);
        return true;
    });
}

}
}

int WINAPI wWinMain(HINSTANCE module, HINSTANCE, PWSTR, int) {
    try {
        auto options = mt::core::parseOptions();
        if (!options) return 2;
        return mt::core::App(std::move(*options)).run(module);
    } catch (...) {
        mt::core::consoleOutput("core.startup_failed\n");
        return 1;
    }
}
