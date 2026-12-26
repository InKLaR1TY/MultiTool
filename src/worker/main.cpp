#include "catalog/catalog.h"
#include "converters/chain.h"
#include "converters/converters.h"
#include "job.h"
#include "progress.h"
#include "shared/i18n.h"
#include "shared/ipc.h"
#include "shared/log.h"
#include "shared/paths.h"
#include "shared/process_launch.h"
#include "shared/settings.h"
#include "shared/strings.h"

#include <algorithm>
#include <charconv>
#include <format>
#include <future>
#include <objbase.h>
#include <shellapi.h>

namespace mt::worker {
namespace {

using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;

bool notify(Json payload) {
    const auto reply = sendNotification(std::move(payload));
    if (!reply.ok) logEvent("worker.notify_failed", 0);
    return reply.ok;
}

int dumpCatalog(const wchar_t* file) {
    std::string error;
    if (writeCatalog(std::filesystem::path(file), &error)) return 0;
    logEvent("worker.catalog_failed", 0);
    return 1;
}

void logFailure(const Row& row) {
    unsigned long code = 0;
    const auto& detail = row.result.errorDetail;
    if (!detail.empty()) std::from_chars(detail.data(), detail.data() + detail.size(), code);
    logEvent(row.result.errorKey, code);
}

bool askPassword(const std::string& action, const Snapshot& snapshot) {
    Json files = Json::Array{};
    for (const auto& row : snapshot.rows) {
        if (row.locked) files.asArray().push_back(wideToUtf8(row.source.native()).value_or(""));
    }
    GUID id{};
    if (files.asArray().empty() || FAILED(CoCreateGuid(&id))) return false;
    const auto list = dataDir() / L"jobs" / std::format(L"{:08x}{:04x}{:04x}.json", id.Data1, id.Data2, id.Data3);
    if (!writeFileAtomic(list, dumpJson(files))) return false;
    if (launchProcess(executableDir() / L"mt-palette.exe", {L"--ask", L"--action", utf8ToWide(action).value_or(L""), L"--files-from", list.native()}))
        return true;
    DeleteFileW(list.c_str());
    return false;
}

int run(HINSTANCE instance, Job job, const Settings& settings) {
    converters::install();
    auto engine = utf8ToWide(settings.root["engines"]["ffmpeg"].asString()).value_or(L"");
    const auto target = job.tool ? tr("action." + job.tool->action) : job.target;
    const auto reportPipe = job.reportPipe;
    const auto trigger = job.trigger;
    const auto action = job.tool ? job.tool->action : std::string{};
    bool asked = false;
    const auto start = Clock::now();
    Batch batch(std::move(job), std::move(engine), converters::registerUserFileActions);
    const auto [theme, light] = progressStyle(settings);
    ProgressWindow window(batch, theme, light, target);
    std::optional<Clock::time_point> closeAt;
    std::vector<Phase> phases;
    std::optional<std::size_t> reported;
    std::future<bool> reporter;
    bool uiFailed = false;
    bool answered = reportPipe.empty();
    bool reopened = false;
    for (;;) {
        MSG msg{};
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) return 1;
            if (msg.message == WM_KEYDOWN && msg.wParam == VK_ESCAPE && window.handle()) {
                SendMessageW(window.handle(), WM_CLOSE, 0, 0);
                continue;
            }
            if (window.handle() && window.visible() && IsDialogMessageW(window.handle(), &msg)) continue;
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }

        auto snapshot = batch.snapshot();
        const auto now = Clock::now();
        if (phases.empty()) phases.resize(snapshot.rows.size(), Phase::Queued);
        for (std::size_t i = 0; i < phases.size(); ++i) {
            const auto phase = snapshot.rows[i].phase;
            if (phase == Phase::Failed && phases[i] != phase) logFailure(snapshot.rows[i]);
            phases[i] = phase;
        }
        if (snapshot.complete() && !asked) {
            asked = true;
            if (trigger.empty() && askPassword(action, snapshot) && std::ranges::all_of(snapshot.rows, &Row::locked)) return 0;
        }
        if (!trigger.empty() && !snapshot.complete()) {
            MsgWaitForMultipleObjectsEx(0, nullptr, 100, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
            continue;
        }
        if (snapshot.complete() && !answered) {
            answered = true;
            if (reportJob(reportPipe, snapshot, trigger) || !trigger.empty()) return snapshot.exitCode();
            logEvent("worker.report_failed", 0);
        }
        if (snapshot.complete() && reported != snapshot.revision &&
            (!reporter.valid() || reporter.wait_for(0ms) == std::future_status::ready)) {
            reporter = std::async(std::launch::async, notify, notification(snapshot));
            reported = snapshot.revision;
        }

        const bool attention = snapshot.needsAttention();
        if (!uiFailed && !window.handle() && (!snapshot.complete() || attention || snapshot.warned) && now - start >= showDelay) {
            uiFailed = !window.create(instance, snapshot);
            if (uiFailed) logEvent("error.worker.window", GetLastError());
        }
        if (!uiFailed && window.handle()) window.update(snapshot);
        if (!snapshot.complete() || attention || window.hovered()) closeAt.reset();
        else if (!closeAt) closeAt = now + (snapshot.warned ? warningDelay : successDelay);

        const WindowState state{window.handle() != nullptr, window.visible(), uiFailed, closeAt && now >= *closeAt};
        if (reported == snapshot.revision && canExit(snapshot, state)) {
            const bool notified = reporter.valid() && reporter.get();
            const bool unseen = attention && !uiFailed && !notified && !reopened && !window.shownSinceCompletion();
            if (!unseen) return snapshot.exitCode();
            reopened = true;
            window.show();
        }

        const DWORD wait = window.animating() ? 25 : snapshot.complete() && now - start >= showDelay ? 125 : 40;
        MsgWaitForMultipleObjectsEx(0, nullptr, wait, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
    }
}

}
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int) {
    using namespace mt;
    using namespace mt::worker;
    int count = 0;
    const auto argv = CommandLineToArgvW(GetCommandLineW(), &count);
    if (!argv) return 2;
    const std::unique_ptr<wchar_t*, decltype(&LocalFree)> owned(argv, LocalFree);
    if (count != 3 || !*argv[2]) return 2;
    try {
        if (std::wstring_view(argv[1]) == L"--dump-catalog") return dumpCatalog(argv[2]);
        if (std::wstring_view(argv[1]) != L"--job") return 2;
        const auto settings = Settings::load();
        setLanguage(settings.root["language"].asString());
        std::string errorKey;
        auto job = consumeJob(argv[2], errorKey, settings.root, converters::registerUserFileActions);
        if (!job) {
            logEvent(errorKey, 0);
            notify(Json::Object{{"titleKey", "worker.title"}, {"bodyKey", errorKey}});
            return 2;
        }
        if (!announceJob(*job)) logEvent("worker.report_failed", 0);
        SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        const HRESULT apartment = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        const int result = run(instance, std::move(*job), settings);
        if (SUCCEEDED(apartment)) CoUninitialize();
        return result;
    } catch (const std::exception&) {
        logEvent("error.convert.unexpected", 0);
        return 1;
    }
}

