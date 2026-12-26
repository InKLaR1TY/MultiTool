#include "notice.h"
#include "page_window.h"

#include "shared/elevated.h"
#include "shared/i18n.h"
#include "shared/ipc.h"
#include "shared/job_file.h"
#include "shared/log.h"
#include "shared/modules.h"
#include "shared/paths.h"
#include "shared/strings.h"

#include <objbase.h>
#include <shellapi.h>

#include <memory>

namespace mt::tools {
namespace {

constexpr int badArguments = 2;
constexpr int notInstalled = 3;
constexpr int notElevated = 4;

int refuse(const ToolInfo& tool, std::string_view key, int code) {
    web::showError("action." + std::string(tool.id), key);
    return code;
}

int runDirect(const ToolInfo& tool, HWND target) {
    std::string error;
    web::Outcome outcome;
    if (const auto library = web::ModuleLibrary::load(executableDir() / L"modules" / toolLibrary(tool.id), &error))
        outcome = library->call(std::string(tool.id) + ".run", Json::Object{}, {nullptr, target}, {}, [](Json) {});
    else outcome = {false, {}, "tools.error.module", error};
    if (!outcome.ok) logEvent(outcome.key, 0);
    if (const auto notice = noticeFor(tool.id, outcome); !notice.isNull()) pipeRequest("notify", notice);
    return outcome.ok ? 0 : 1;
}

int runAlarm() {
    const auto library = web::ModuleLibrary::load(executableDir() / L"modules" / toolLibrary("help.alarm"));
    if (!library || !library->has("help.alarm")) return 1;
    const auto delivery = deliverAlarms([&](const Json& input) { return library->call("help.alarm", input, {}, {}, [](Json) {}); },
        [](std::string_view type, const Json& payload) { return pipeRequest(type, payload); });
    return delivery == Delivery::Failed ? 1 : 0;
}

int runElevated(const std::wstring& channel) noexcept {
    if (!processElevated()) return notElevated;
    try {
        const auto library = web::ModuleLibrary::load(executableDir() / L"modules" / toolLibrary("system."));
        return library && serveElevated(channel, [&](const Json& request) -> Json {
            const auto outcome = library->call("elevated.apply", request, {}, {}, [](Json) {});
            return Json::Object{{"ok", outcome.ok}, {"data", outcome.data}, {"key", outcome.key}, {"detail", outcome.detail}};
        }) ? 0 : 1;
    } catch (...) {
        return 1;
    }
}

bool showPrevious(const ToolInfo& tool) {
    HWND prior = nullptr;
    while ((prior = FindWindowExW(nullptr, prior, windowClass(tool.id).c_str(), nullptr)) != nullptr) {
        if (!IsWindowVisible(prior)) continue;
        if (IsIconic(prior)) ShowWindow(prior, SW_RESTORE);
        SetForegroundWindow(prior);
        return true;
    }
    return false;
}

int runWindow(HINSTANCE instance, const Options& options, Settings settings, int command) {
    const auto& tool = *options.tool;
    Task task;
    if (options.job.empty()) {
        if (showPrevious(tool)) return 0;
    } else {
        std::string error;
        const auto job = ownJobFile(options.job) ? takeJobFile(options.job, error) : std::nullopt;
        auto read = job ? readTask(*job) : std::nullopt;
        if (!read) return refuse(tool, "tools.error.job", badArguments);
        task = std::move(*read);
    }
    int result = 1;
    bool stopped = true;
    {
        ToolWindow window(tool, std::move(task), options.window, std::move(settings));
        if (!window.available() || !window.create(instance, command)) return 1;
        if (command != SW_SHOWNOACTIVATE) SetForegroundWindow(window.window());
        result = window.loop();
        stopped = window.finish();
    }
    if (!stopped) TerminateProcess(GetCurrentProcess(), static_cast<UINT>(result));
    return result;
}

int run(HINSTANCE instance, std::span<const std::wstring_view> args, int command) {
    auto options = readOptions(args);
    if (!options) return badArguments;
    if (options->mode == Mode::Elevated) return runElevated(options->channel);
    auto settings = Settings::load();
    setLanguage(settings.root["language"].asString());
    if (options->mode == Mode::Alarm) return runAlarm();
    if (options->window && !IsWindow(options->window)) options->window = nullptr;
    if (!moduleInstalled(options->tool->id)) return refuse(*options->tool, "tools.error.absent", notInstalled);
    if (options->mode == Mode::Run) return runDirect(*options->tool, options->window);
    return runWindow(instance, *options, std::move(settings), command);
}

}
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int command) {
    int count = 0;
    const auto argv = CommandLineToArgvW(GetCommandLineW(), &count);
    if (!argv) return 2;
    const std::unique_ptr<wchar_t*, decltype(&LocalFree)> owned(argv, LocalFree);
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) return 1;
    int result = 1;
    try {
        const std::vector<std::wstring_view> args(argv + 1, argv + count);
        result = mt::tools::run(instance, args, command);
    } catch (const std::exception&) {
        mt::logEvent("tools.error.failed", 0);
        mt::web::showError("tools.window", "tools.error.failed");
    }
    CoUninitialize();
    return result;
}
