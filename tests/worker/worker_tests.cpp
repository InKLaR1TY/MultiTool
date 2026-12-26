#include "convert/tools.h"
#include "job.h"
#include "progress.h"
#include "shared/paths.h"
#include "shared/process_launch.h"
#include "shared/strings.h"
#include "test.h"

#include <chrono>
#include <objbase.h>

using namespace std::chrono_literals;
namespace fs = std::filesystem;
using namespace mt::worker;

namespace {

struct Space {
    fs::path folder;

    Space() {
        GUID id{};
        MT_CHECK(SUCCEEDED(CoCreateGuid(&id)));
        wchar_t name[40]{};
        MT_CHECK(StringFromGUID2(id, name, 40) != 0);
        folder = fs::current_path() / (std::wstring(L"worker тест ") + name);
        MT_CHECK(fs::create_directory(folder));
    }

    ~Space() {
        std::error_code ignored;
        fs::remove_all(folder, ignored);
    }
};

void bitmap(const fs::path& path) {
    constexpr unsigned char data[] = {
        'B', 'M', 58, 0, 0, 0, 0, 0, 0, 0, 54, 0, 0, 0,
        40, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 24, 0,
        0, 0, 0, 0, 4, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
        0, 0, 0, 0, 0, 0, 0, 0, 10, 80, 240, 0
    };
    MT_CHECK(mt::writeFileAtomic(path, {reinterpret_cast<const char*>(data), sizeof(data)}));
}

Snapshot waitFor(Batch& batch, const auto& predicate) {
    const auto deadline = std::chrono::steady_clock::now() + 4s;
    do {
        const auto result = batch.snapshot();
        if (predicate(result)) return result;
        std::this_thread::sleep_for(10ms);
    } while (std::chrono::steady_clock::now() < deadline);
    MT_CHECK(false);
    return {};
}

}

MT_TEST(consumes_worker_contract_with_500_unicode_paths) {
    Space space;
    const auto file = space.folder / L"задание.json";
    mt::Json::Array paths(500, "C:\\пример теста\\%abc.bmp");
    const mt::Json request = mt::Json::Object{{"action", "file.convert"}, {"files", std::move(paths)},
        {"params", mt::Json::Object{{"to", "PNG"}}}};
    MT_CHECK(mt::writeFileAtomic(file, "\xEF\xBB\xBF" + mt::dumpJson(request)));
    std::string error;
    const auto job = consumeJob(file, error);
    MT_CHECK(job.has_value());
    MT_CHECK(error.empty());
    MT_CHECK(!fs::exists(file));
    MT_EQ(job->files.size(), 500U);
    MT_EQ(job->files.front().native(), L"C:\\пример теста\\%abc.bmp");
    MT_EQ(job->target, "png");
}

MT_TEST(rejects_malformed_jobs_and_consumes_them) {
    Space space;
    const auto file = space.folder / L"bad.json";
    std::string error;
    for (const std::string_view text : {"{", R"({"action":"file.hash","files":["a"],"params":{"to":"png"}})",
        R"({"action":"file.convert","files":["a"],"params":{"to":"../png"}})",
        R"({"action":"file.convert","files":["a\u0000b"],"params":{"to":"png"}})",
        R"({"action":"file.convert","files":[42],"params":{"to":"png"}})",
        R"({"action":"file.convert","files":[],"params":{"to":"png"}})"}) {
        MT_CHECK(mt::writeFileAtomic(file, text));
        MT_CHECK(!consumeJob(file, error));
        MT_EQ(error, "error.worker.job_invalid");
        MT_CHECK(!fs::exists(file));
    }
    MT_CHECK(!consumeJob(file, error));
    MT_EQ(error, "error.worker.job_read");
}

MT_TEST(batch_reports_partial_success_and_retries_only_failed_file) {
    Space space;
    const auto good = space.folder / L"исходный.bmp";
    const auto bad = space.folder / L"сломанный.bmp";
    bitmap(good);
    MT_CHECK(mt::writeFileAtomic(bad, "BM"));
    Batch batch({{good, bad}, "png"}, {});
    const auto first = waitFor(batch, [](const auto& value) { return value.complete(); });
    MT_EQ(first.rows[0].phase, Phase::Done);
    MT_EQ(first.rows[1].phase, Phase::Failed);
    MT_EQ(mt::detectFormat(first.rows[0].result.output), "png");
    MT_EQ(first.exitCode(), 1);
    const auto failure = notification(first);
    MT_EQ(failure["bodyKey"].asString(), "worker.notify_failed");
    MT_EQ(failure["succeeded"].asInt(), 1);
    MT_EQ(failure["failed"].asInt(), 1);
    MT_EQ(failure["total"].asInt(), 2);

    bitmap(bad);
    batch.retry(0);
    batch.retry(1);
    const auto final = waitFor(batch, [](const auto& value) { return value.complete() && !value.failed; });
    MT_EQ(final.rows[0].result.output, first.rows[0].result.output);
    MT_EQ(mt::detectFormat(final.rows[1].result.output), "png");
    MT_CHECK(!fs::exists(space.folder / L"исходный (2).png"));
    MT_EQ(final.exitCode(), 0);
    MT_EQ(final.revision, first.revision + 1);
    MT_EQ(notification(final)["bodyKey"].asString(), "worker.notify_done");
}

MT_TEST(window_hides_and_reopens_through_worker_message) {
    const auto instance = GetModuleHandleW(nullptr);
    mt::Settings settings;
    auto theme = settings.theme();
    theme.animations = false;
    const Job job{{L"one", L"two", L"three", L"four"}, "png"};
    Batch batch(job, {});
    auto snapshot = batch.snapshot();
    ProgressWindow window(batch, theme, false, "png");
    MT_CHECK(window.create(instance, snapshot));
    MT_CHECK(window.visible());
    MT_CHECK((GetWindowLongPtrW(window.handle(), GWL_EXSTYLE) & WS_EX_TOPMOST) != 0);
    SendMessageW(window.handle(), WM_PAINT, 0, 0);
    SendMessageW(window.handle(), WM_MOUSEWHEEL, MAKEWPARAM(0, static_cast<WORD>(-WHEEL_DELTA)), 0);
    SendMessageW(window.handle(), WM_CLOSE, 0, 0);
    MT_CHECK(!window.visible());
    const auto show = RegisterWindowMessageW(controlMessage.data());
    MT_CHECK(show != 0);
    SendMessageW(window.handle(), show, 0, 0);
    MT_CHECK(window.visible());
    MT_EQ(showDelay.count(), 700);
    MT_EQ(successDelay.count(), 4000);
}

MT_TEST(progress_uses_separate_light_and_dark_colors) {
    mt::Settings settings;
    settings.root = mt::parseJson(R"({"theme":{"mode":"purple-dark","light":{"surface":"#EFEFFF"},
        "dark":{"surface":"#121212"},"animations":false}})").value();
    const auto dark = progressStyle(settings);
    MT_CHECK(!dark.light);
    MT_EQ(dark.theme.surface, 0x121212U);
    MT_CHECK(!dark.theme.animations);
    settings.root["theme"]["mode"] = "purple-light";
    const auto light = progressStyle(settings);
    MT_CHECK(light.light);
    MT_EQ(light.theme.surface, 0xefefffU);
    const auto defaults = progressStyle(mt::Settings{});
    MT_EQ(defaults.theme.border, 0x383343U);
    MT_EQ(defaults.theme.textMuted, 0xa4a0aeU);
}

MT_TEST(job_size_limit_is_sixteen_megabytes) {
    Space space;
    const auto file = space.folder / L"large.json";
    mt::Json::Array paths(20000, "C:\\" + std::string(200, 'x') + ".bmp");
    const mt::Json request = mt::Json::Object{{"action", "file.convert"}, {"files", std::move(paths)},
        {"params", mt::Json::Object{{"to", "png"}}}};
    const auto text = mt::dumpJson(request);
    MT_CHECK(text.size() > 4U * 1024 * 1024);
    MT_CHECK(mt::writeFileAtomic(file, text));
    std::string error;
    const auto job = consumeJob(file, error);
    MT_CHECK(job && job->files.size() == 20000U);
}

MT_TEST(job_takes_missing_choices_from_settings) {
    Space space;
    const auto file = space.folder / L"job.json";
    const auto settings = mt::parseJson(R"({"converter":{"destination":"folder","folder":"D:\\Out","rememberFormat":false}})").value();
    std::string error;
    MT_CHECK(mt::writeFileAtomic(file, R"({"action":"file.convert","files":["C:\\a"],"params":{"to":"png"}})"));
    const auto usual = consumeJob(file, error, settings);
    MT_CHECK(usual && usual->folder);
    MT_EQ(usual->folder->native(), L"D:\\Out");
    MT_CHECK(!usual->rememberFormat);
    MT_CHECK(mt::writeFileAtomic(file, R"({"action":"file.convert","files":["C:\\a"],"params":{"to":"png","destination":"adjacent"}})"));
    const auto overridden = consumeJob(file, error, settings);
    MT_CHECK(overridden && !overridden->folder);
}

MT_TEST(batch_saves_to_the_chosen_folder_and_remembers_the_target) {
    Space space;
    const auto source = space.folder / L"точка.bmp";
    const auto folder = space.folder / L"готово";
    bitmap(source);
    MT_CHECK(fs::create_directory(folder));
    MT_CHECK(mt::rememberTarget("bmp", "gif"));
    Batch batch({{source}, "png", {}, folder, true}, {});
    const auto done = waitFor(batch, [](const auto& value) { return value.complete(); });
    MT_EQ(done.failed, 0U);
    MT_EQ(done.rows[0].result.output, folder / L"точка.png");
    MT_EQ(mt::rememberedTarget("bmp"), "png");
    MT_EQ(mt::targetChoices({source.native()}).preferred, "png");
    Batch lost({{source}, "gif", {}, space.folder / L"нет", true}, {});
    const auto failed = waitFor(lost, [](const auto& value) { return value.complete(); });
    MT_EQ(failed.rows[0].result.errorKey, "error.convert.folder_missing");
    MT_EQ(mt::rememberedTarget("bmp"), "png");
}

MT_TEST(remaining_time_shows_hours) {
    MT_EQ(timeLeft(72), L"1:12");
    MT_EQ(timeLeft(3600), L"1:00:00");
    MT_EQ(timeLeft(7384), L"2:03:04");
}

MT_TEST(worker_leaves_when_the_user_closes_a_window_with_problems) {
    Snapshot snapshot;
    snapshot.rows.resize(1);
    MT_CHECK(!canExit(snapshot, {true, false, false, false}));
    snapshot.finished = 1;
    MT_CHECK(canExit(snapshot, {false, false, false, false}));
    MT_CHECK(!canExit(snapshot, {true, true, false, false}));
    MT_CHECK(canExit(snapshot, {true, true, false, true}));
    for (auto* problem : {&snapshot.failed, &snapshot.warned}) {
        *problem = 1;
        MT_CHECK(!canExit(snapshot, {false, false, false, false}));
        MT_EQ(canExit(snapshot, {true, true, false, true}), problem == &snapshot.warned);
        MT_CHECK(!canExit(snapshot, {true, true, false, false}));
        MT_CHECK(canExit(snapshot, {true, false, false, false}));
        MT_CHECK(canExit(snapshot, {false, false, true, false}));
        *problem = 0;
    }
}

MT_TEST(warnings_reach_the_notification_and_keep_success) {
    Snapshot snapshot;
    snapshot.rows.resize(1);
    snapshot.finished = snapshot.warned = 1;
    MT_EQ(notification(snapshot)["bodyKey"].asString(), "worker.notify_warning");
    MT_EQ(snapshot.exitCode(), 0);
    mt::ConvertResult result;
    result.warningKey = "worker.warning.short";
    result.warningDetail = "0:05 / 0:10";
    MT_CHECK(fullMessage(result).find("0:05 / 0:10") != std::string::npos);
    MT_CHECK(fullMessage(result).find("%1") == std::string::npos);
}

MT_TEST(second_window_is_placed_above_the_first) {
    auto theme = mt::Settings{}.theme();
    theme.animations = false;
    const auto instance = GetModuleHandleW(nullptr);
    Batch batch({{L"one"}, "png"}, {});
    ProgressWindow first(batch, theme, false, "png"), second(batch, theme, false, "png");
    MT_CHECK(first.create(instance, batch.snapshot()));
    MT_CHECK(second.create(instance, batch.snapshot()));
    RECT lower{}, upper{}, overlap{};
    MT_CHECK(GetWindowRect(first.handle(), &lower) && GetWindowRect(second.handle(), &upper));
    MT_CHECK(!IntersectRect(&overlap, &lower, &upper));
    MT_CHECK(upper.bottom <= lower.top);
}

MT_TEST(failed_row_shows_log_before_retry) {
    Space space;
    const auto broken = space.folder / L"битый.bmp";
    MT_CHECK(mt::writeFileAtomic(broken, "BM"));
    Batch batch({{broken}, "png"}, {});
    const auto failed = waitFor(batch, [](const auto& value) { return value.complete(); });
    auto theme = mt::Settings{}.theme();
    theme.animations = false;
    ProgressWindow window(batch, theme, false, "png");
    MT_CHECK(window.create(GetModuleHandleW(nullptr), failed));
    RECT log{}, retry{};
    MT_CHECK(GetWindowRect(GetDlgItem(window.handle(), 110), &log) && GetWindowRect(GetDlgItem(window.handle(), 111), &retry));
    MT_CHECK(log.right <= retry.left);
}

MT_TEST(worker_process_exits_after_its_failed_window_is_closed) {
    Space space;
    const auto broken = space.folder / L"битый.bmp";
    const auto job = space.folder / L"job.json";
    MT_CHECK(mt::writeFileAtomic(broken, "BM"));
    MT_CHECK(mt::writeFileAtomic(job, mt::dumpJson(mt::Json::Object{{"action", "file.convert"},
        {"files", mt::Json::Array{mt::wideToUtf8(broken.native()).value()}}, {"params", mt::Json::Object{{"to", "png"}}}})));
    const auto child = mt::launchProcess(mt::executableDir() / L"mt-worker.exe", {L"--job", job.native()});
    MT_CHECK(child);
    const auto deadline = std::chrono::steady_clock::now() + 10s;
    HWND window = nullptr;
    while (!window && std::chrono::steady_clock::now() < deadline) {
        for (HWND next = nullptr; (next = FindWindowExW(nullptr, next, windowClass.data(), nullptr)) != nullptr;) {
            DWORD owner = 0;
            GetWindowThreadProcessId(next, &owner);
            if (owner == GetProcessId(child.get()) && IsWindowVisible(next)) window = next;
        }
        std::this_thread::sleep_for(20ms);
    }
    std::this_thread::sleep_for(300ms);
    if (window) PostMessageW(window, WM_CLOSE, 0, 0);
    const auto waited = WaitForSingleObject(child.get(), 8000);
    if (waited != WAIT_OBJECT_0) TerminateProcess(child.get(), 9);
    MT_CHECK(window != nullptr);
    MT_EQ(waited, WAIT_OBJECT_0);
    DWORD exitCode = 0;
    MT_CHECK(GetExitCodeProcess(child.get(), &exitCode));
    MT_EQ(exitCode, 1UL);
}

MT_TEST(worker_succeeds_without_the_tray_process) {
    Space space;
    const auto source = space.folder / L"точка.bmp";
    const auto job = space.folder / L"job.json";
    bitmap(source);
    MT_CHECK(mt::writeFileAtomic(job, mt::dumpJson(mt::Json::Object{{"action", "file.convert"},
        {"files", mt::Json::Array{mt::wideToUtf8(source.native()).value()}}, {"params", mt::Json::Object{{"to", "png"}}}})));
    const auto child = mt::launchProcess(mt::executableDir() / L"mt-worker.exe", {L"--job", job.native()});
    const auto waited = WaitForSingleObject(child.get(), 15000);
    if (waited != WAIT_OBJECT_0) TerminateProcess(child.get(), 9);
    MT_EQ(waited, WAIT_OBJECT_0);
    DWORD exitCode = 9;
    MT_CHECK(GetExitCodeProcess(child.get(), &exitCode));
    MT_EQ(exitCode, 0UL);
}

MT_TEST(worker_executable_rejects_bad_arguments) {
    const auto child = mt::launchProcess(mt::executableDir() / L"mt-worker.exe", {L"--bad"});
    MT_CHECK(child);
    const auto waited = WaitForSingleObject(child.get(), 3000);
    if (waited != WAIT_OBJECT_0) {
        TerminateProcess(child.get(), 1);
        WaitForSingleObject(child.get(), 3000);
    }
    MT_EQ(waited, WAIT_OBJECT_0);
    DWORD exitCode = 0;
    MT_CHECK(GetExitCodeProcess(child.get(), &exitCode));
    MT_EQ(exitCode, 2UL);
}


MT_TEST(worker_notifies_through_a_private_pipe) {
    const auto name = L"\\\\.\\pipe\\MultiTool.WorkerTest." + std::to_wstring(GetCurrentProcessId()) +
        L"." + std::to_wstring(GetTickCount64());
    mt::PipeServer server;
    std::string error;
    MT_CHECK(server.start([](auto type, const mt::Json& payload) {
        if (type != "notify" || payload["title"].asString().empty() || payload["body"].asString().empty())
            return mt::PipeReply{false, {}, "unexpected request"};
        return mt::PipeReply{true, payload, {}};
    }, &error, name));
    Snapshot result;
    result.rows.resize(2);
    result.finished = 2;
    result.cancelled = 1;
    const auto reply = sendNotification(notification(result), name);
    MT_CHECK(reply.ok);
    MT_EQ(reply.payload["bodyKey"].asString(), "worker.notify_cancelled");
    MT_EQ(reply.payload["cancelled"].asInt(), 1);
}

MT_TEST(worker_runs_file_tools_and_keeps_group_jobs_together) {
    Space space;
    const auto file = space.folder / L"tool.json";
    std::string error;
    mt::setToolHandler("archive", [](std::string_view id, const mt::ActionContext& context, const mt::Json& params) {
        mt::ActionResult result;
        result.ok = context.files.size() == 2 && id == "archive.create" && params["format"].asString() == "7z";
        result.outputs = {context.files.front()};
        if (!result.ok) result.errorKey = "error.archive.empty";
        return result;
    });
    const mt::Json settings = mt::Json::Object{{"actionParams", mt::Json::Object{{"archive.create", mt::Json::Object{{"format", "7z"}}}}}};
    MT_CHECK(mt::writeFileAtomic(file, R"({"action":"archive.create","files":["C:\\a.txt","C:\\b.txt"],"params":{}})"));
    const auto job = consumeJob(file, error, settings);
    MT_CHECK(job && job->tool && job->tool->together);
    Batch batch(*job, {});
    const auto done = waitFor(batch, [](const auto& value) { return value.complete(); });
    MT_EQ(done.rows.size(), 1U);
    MT_EQ(done.rows.front().phase, Phase::Done);
    MT_CHECK(mt::writeFileAtomic(file, R"({"action":"archive.unknown","files":["a"]})"));
    MT_CHECK(!consumeJob(file, error, settings));
    MT_EQ(error, "error.worker.job_invalid");
}

MT_TEST(locked_archive_asks_for_a_password_instead_of_failing) {
    mt::setToolHandler("archive", [](std::string_view, const mt::ActionContext&, const mt::Json&) {
        mt::ActionResult result;
        result.errorKey = "error.archive.password";
        return result;
    });
    Job job{{L"C:\\secret.zip"}, {}};
    job.tool = ToolCall{"archive.extract", mt::Json::Object{}, false};
    Batch asking(job, {});
    const auto locked = waitFor(asking, [](const auto& value) { return value.complete(); });
    MT_CHECK(locked.rows.front().locked);
    MT_EQ(locked.failed, 0U);
    job.reportPipe = L"\\\\.\\pipe\\MultiTool.Job.test";
    Batch silent(job, {});
    MT_EQ(waitFor(silent, [](const auto& value) { return value.complete(); }).failed, 1U);
}
