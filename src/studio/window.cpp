#include "operations.h"
#include "i18n.h"
#include "ipc.h"
#include "paths.h"
#include "web/window.h"

#include <objbase.h>

#include <atomic>
#include <memory>
#include <thread>

namespace mt::studio {
namespace {

constexpr wchar_t windowClass[] = L"MultiTool.Studio";
constexpr UINT_PTR reloadTimer = web::Window::firstTimer;
constexpr UINT settleTime = 200;
constexpr ULONGLONG exitLimit = 5000;
constexpr std::chrono::milliseconds coreTimeout{1000};
constexpr UINT filesTouched = web::Window::firstMessage;
constexpr UINT workFinished = web::Window::firstMessage + 1;

struct Finished {
    Json message;
    std::string engine;
};

std::shared_ptr<std::atomic<int>> notifying = std::make_shared<std::atomic<int>>(0);

void postWork(HWND window, Json message, std::string engine = {}) {
    auto finished = std::make_unique<Finished>(std::move(message), std::move(engine));
    if (PostMessageW(window, workFinished, 0, reinterpret_cast<LPARAM>(finished.get()))) finished.release();
}

void tellCore(HWND window, Json reply, bool answer) {
    ++*notifying;
    std::thread([window, reply = std::move(reply), answer, pending = notifying]() mutable {
        const auto core = pipeRequest("settings_changed", Json::Object{}, coreTimeout);
        if (answer) {
            if (const auto* failed = core.payload.find("failedHotkeys"); failed && failed->isArray()) {
                reply["data"]["failedHotkeys"] = *failed;
            }
            postWork(window, std::move(reply));
        }
        --*pending;
    }).detach();
}

class FolderWatch {
public:
    ~FolderWatch() {
        if (stop_) SetEvent(stop_.get());
        if (thread_.joinable()) thread_.join();
    }

    void start(HWND window) {
        std::error_code ignored;
        std::filesystem::create_directories(dataDir(), ignored);
        const HANDLE change = FindFirstChangeNotificationW(dataDir().c_str(), FALSE,
            FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_LAST_WRITE);
        if (change == INVALID_HANDLE_VALUE) return;
        stop_.reset(CreateEventW(nullptr, TRUE, FALSE, nullptr));
        thread_ = std::thread([window, change, stop = stop_.get()] {
            const HANDLE events[] = {stop, change};
            while (WaitForMultipleObjects(2, events, FALSE, INFINITE) == WAIT_OBJECT_0 + 1) {
                PostMessageW(window, filesTouched, 0, 0);
                if (!FindNextChangeNotification(change)) break;
            }
            FindCloseChangeNotification(change);
        });
    }

private:
    WinHandle stop_;
    std::thread thread_;
};

web::WindowOptions options() {
    web::WindowOptions result;
    result.className = windowClass;
    result.folder = L"studio-ui";
    result.profile = L"studio-webview";
    result.placement = L"studio-window.json";
    result.titleKey = "studio.window";
    result.errorPrefix = "studio.error.";
    return result;
}

class Studio : public web::Window {
public:
    Studio() : Window(options()) {}

    bool open(HINSTANCE instance, int command) {
        if (!available()) return false;
        operations.browserVersion = browserVersion();
        return create(instance, command);
    }

    Operations operations{};

protected:
    const Json& settings() const override { return operations.settings.root; }
    Theme theme() const override { return operations.settings.theme(); }

    void receive(std::string_view body, const std::vector<std::filesystem::path>&) override {
        const auto request = decode(body);
        if (!request) {
            if (const auto reply = refusal(body)) post(*reply);
            return;
        }
        const auto engine = operations.configuredEngine();
        auto outcome = operations.call(*request);
        outcome.reply["id"] = request->id;
        appearance();
        if (request->method == "getState" || engine != operations.configuredEngine()) findEngine();
        if (outcome.notifyCore) {
            if (closing()) post(outcome.reply);
            tellCore(window(), std::move(outcome.reply), !closing());
        } else {
            post(outcome.reply);
        }
        if (outcome.outside) reread();
    }

    bool handle(UINT message, WPARAM wParam, LPARAM lParam) override {
        switch (message) {
        case WM_NCCREATE:
            operations.window = window();
            operations.event = [target = window()](Json data) { postWork(target, Json::Object{{"event", "modules"}, {"data", std::move(data)}}); };
            return false;
        case WM_TIMER:
            if (wParam == reloadTimer) checkFiles();
            return true;
        case filesTouched: SetTimer(window(), reloadTimer, settleTime, nullptr); return true;
        case workFinished: {
            const std::unique_ptr<Finished> work(reinterpret_cast<Finished*>(lParam));
            finish(*work);
            return true;
        }
        default: return false;
        }
    }

private:
    void findEngine() {
        auto configured = operations.configuredEngine();
        std::thread([target = window(), configured = std::move(configured)] {
            Json found;
            try {
                found = probeEngine(configured);
            } catch (const std::exception&) {
                found = Json::Object{{"found", false}, {"version", ""}, {"path", ""}, {"pending", false}};
            }
            postWork(target, Json::Object{{"event", "engine"}, {"data", std::move(found)}}, configured);
        }).detach();
    }

    void finish(const Finished& work) {
        if (work.message["event"].asString() == "engine") {
            if (work.engine != operations.configuredEngine()) return;
            operations.engine = work.message["data"];
        }
        post(work.message);
    }

    void reread() {
        try {
            auto state = operations.state()["data"];
            post(Json::Object{{"event", "changed"}, {"data", std::move(state)}});
        } catch (const std::exception&) {
            SetTimer(window(), reloadTimer, settleTime * 5, nullptr);
        }
    }

    void checkFiles() {
        KillTimer(window(), reloadTimer);
        if (closing() || !ready()) return;
        try {
            const auto engine = operations.configuredEngine();
            auto state = operations.outsideChange();
            if (!state) return;
            appearance();
            post(Json::Object{{"event", "changed"}, {"data", std::move(*state)}});
            if (engine != operations.configuredEngine()) findEngine();
        } catch (const std::exception&) {
            SetTimer(window(), reloadTimer, settleTime * 5, nullptr);
        }
    }
};

int run(HINSTANCE instance, int command) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    Studio state;
    setLanguage(static_cast<const Json&>(state.operations.settings.root)["language"].asString());
    WinHandle instanceLock;
    for (const auto started = GetTickCount64();;) {
        instanceLock.reset(CreateMutexW(nullptr, FALSE, L"Local\\MultiTool.Studio"));
        if (!instanceLock || GetLastError() != ERROR_ALREADY_EXISTS) break;
        const auto prior = FindWindowW(windowClass, nullptr);
        if (prior && IsWindowVisible(prior)) {
            if (IsIconic(prior)) ShowWindow(prior, SW_RESTORE);
            SetForegroundWindow(prior);
            return 0;
        }
        if (GetTickCount64() - started > exitLimit + 1000) return 0;
        instanceLock.reset();
        Sleep(50);
    }
    if (!state.open(instance, command)) return 1;
    FolderWatch watch;
    watch.start(state.window());
    const int result = state.loop();
    for (const auto stopped = GetTickCount64(); *notifying > 0 && GetTickCount64() - stopped < exitLimit;) Sleep(10);
    return result;
}

}
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int command) {
    const auto initialized = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (FAILED(initialized)) return 1;
    int result = 1;
    try {
        result = mt::studio::run(instance, command);
    } catch (const std::exception&) {
        mt::web::showError("studio.window", "studio.error.io");
    }
    CoUninitialize();
    return result;
}
