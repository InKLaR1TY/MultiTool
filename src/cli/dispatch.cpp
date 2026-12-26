#include "cli.h"
#include "convert/convert.h"
#include "shared/i18n.h"
#include "shared/paths.h"
#include "shared/strings.h"
#include "shared/tool_launch.h"
#include "shared/win_handle.h"

#include <objbase.h>
#include <shellapi.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <thread>

namespace mt {
namespace {

using namespace std::chrono_literals;

constexpr std::size_t maxJobBytes = 16 * 1024 * 1024;

std::wstring uniqueName() {
    GUID guid{};
    wchar_t name[39]{};
    if (FAILED(CoCreateGuid(&guid)) || !StringFromGUID2(guid, name, static_cast<int>(std::size(name)))) return {};
    return name;
}

ActionResult launchWithFiles(const std::filesystem::path& data, std::wstring_view executable,
    std::vector<std::wstring> arguments, const Json& document, const StartProcess& start) {
    const auto name = uniqueName();
    if (name.empty()) return {false, {}, "cli.error.job", {}};
    const auto path = std::filesystem::absolute(data) / L"jobs" / (name + L".json");
    std::string error;
    if (!writeFileAtomic(path, dumpJson(document), &error)) return {false, {}, "cli.error.job", error};
    try {
        arguments.push_back(path.native());
        if (start(executable, arguments, error)) return {true, {}, {}, {}};
    } catch (const std::exception&) {
        error.clear();
    }
    std::error_code cleanup;
    std::filesystem::remove(path, cleanup);
    if (cleanup) error += " (" + std::to_string(cleanup.value()) + ")";
    return {false, {}, "cli.error.launch", error};
}

std::optional<Json::Array> encodeFiles(const ActionContext& context) {
    Json::Array files;
    for (const auto& file : context.files) {
        const auto utf8 = wideToUtf8(std::filesystem::absolute(file).native());
        if (!utf8 || utf8->empty()) return std::nullopt;
        files.emplace_back(*utf8);
    }
    if (files.empty()) return std::nullopt;
    return files;
}

struct WorkerReport {
    WinHandle announced{CreateEventW(nullptr, TRUE, FALSE, nullptr)};
    WinHandle finished{CreateEventW(nullptr, TRUE, FALSE, nullptr)};
    std::atomic<DWORD> process = 0;
    Json payload;

    PipeReply receive(std::string_view type, const Json& message) {
        if (type == "ping") {
            process = static_cast<DWORD>(message["process"].asInt());
            SetEvent(announced.get());
            return {true, {}, {}};
        }
        if (type != "notify" || !message["exitCode"].isInt() || WaitForSingleObject(finished.get(), 0) == WAIT_OBJECT_0)
            return {false, {}, "pipe.invalid_request"};
        payload = message;
        SetEvent(finished.get());
        return {true, {}, {}};
    }

    ActionResult wait() const {
        constexpr DWORD startLimit = 15000;
        if (WaitForSingleObject(announced.get(), startLimit) != WAIT_OBJECT_0) return {false, {}, "error.worker.stopped", {}};
        const WinHandle worker(OpenProcess(SYNCHRONIZE, FALSE, process));
        const HANDLE events[] = {finished.get(), worker.get()};
        if (WaitForMultipleObjects(worker ? 2UL : 1UL, events, FALSE, worker ? INFINITE : 0) != WAIT_OBJECT_0)
            return {false, {}, "error.worker.stopped", {}};
        const auto& message = payload["bodyKey"].asString();
        if (payload["exitCode"].asInt() != 0) return {false, {}, message, payload["detail"].asString()};
        return {true, payload["warned"].asInt() ? tr(message) + (payload["detail"].asString().empty() ? "" : " " + payload["detail"].asString()) : std::string{}, {}, {}};
    }
};

}

ActionResult queueConversion(const ActionContext& context, const Json& params,
    const std::filesystem::path& data, const StartProcess& start, Completion completion) {
    if (params["to"].asString().empty()) return {false, {}, "error.action.params", {}};
    if (!isConvertTarget(params["to"].asString())) return {false, {}, "error.convert.target", params["to"].asString()};
    for (const auto& file : context.files) {
        std::error_code error;
        if (!std::filesystem::is_regular_file(extendedPath(file), error))
            return {false, {}, "error.convert.missing", wideToUtf8(file).value_or("")};
    }
    return queueJob("file.convert", context, params, data, start, completion);
}

ActionResult queueJob(std::string_view action, const ActionContext& context, const Json& params,
    const std::filesystem::path& data, const StartProcess& start, Completion completion) {
    const auto files = encodeFiles(context);
    if (!files) return {false, {}, "error.action.params", {}};
    for (const auto& file : context.files) {
        std::error_code error;
        if (!std::filesystem::exists(extendedPath(file), error)) return {false, {}, "error.convert.missing", wideToUtf8(file).value_or("")};
    }
    Json job = Json::Object{{"action", std::string(action)}, {"files", *files}, {"params", params}};
    if (dumpJson(job).size() > maxJobBytes - 1024) return {false, {}, "cli.error.job", {}};
    if (completion == Completion::Started) return launchWithFiles(data, L"mt-worker.exe", {L"--job"}, job, start);

    const auto pipe = L"\\\\.\\pipe\\MultiTool.Job." + uniqueName();
    job["report"] = wideToUtf8(pipe).value();
    WorkerReport report;
    PipeServer server;
    std::string error;
    if (!report.announced || !report.finished ||
        !server.start([&](auto type, const Json& payload) { return report.receive(type, payload); }, &error, pipe))
        return {false, {}, "cli.error.launch", error};
    const auto launched = launchWithFiles(data, L"mt-worker.exe", {L"--job"}, job, start);
    return launched.ok ? report.wait() : launched;
}

ActionResult openToolWindow(std::string_view action, const ActionContext& context, const Json& params,
    const std::filesystem::path& data, const StartProcess& start) {
    const auto* tool = findToolWindow(action);
    if (!tool) return {false, {}, "error.action.unknown", {}};
    if (context.kind != ContextKind::None && context.kind != tool->context) return {false, {}, "error.action.context", {}};
    auto target = toolTarget(action, context, nullptr);
    for (auto& file : target.files) {
        std::error_code error;
        file = std::filesystem::absolute(file).native();
        if (!std::filesystem::exists(extendedPath(file), error)) return {false, {}, "error.convert.missing", wideToUtf8(file).value_or("")};
    }
    auto arguments = toolWindowArguments(*tool, tool->context == ContextKind::None ? GetForegroundWindow() : nullptr);
    const auto job = toolJob(target, params);
    if (!job.isNull() && tool->window) {
        if (dumpJson(job).size() > maxJobBytes - 1024) return {false, {}, "cli.error.job", {}};
        arguments.push_back(L"--job");
        return launchWithFiles(data, L"mt-tools.exe", std::move(arguments), job, start);
    }
    std::string error;
    if (!start(L"mt-tools.exe", arguments, error)) return {false, {}, "cli.error.launch", error};
    return {true, {}, {}, {}};
}

ActionResult openFileMenu(const ActionContext& context, std::wstring_view style, POINT cursor, HWND window,
    const std::filesystem::path& data, const StartProcess& start) {
    const auto files = encodeFiles(context);
    if (!files) return {false, {}, "error.action.context", {}};
    return launchWithFiles(data, L"mt-palette.exe",
        {L"--style", std::wstring(style), L"--trigger", L"click", L"--x", std::to_wstring(cursor.x),
            L"--y", std::to_wstring(cursor.y), L"--window",
            std::to_wstring(reinterpret_cast<UINT_PTR>(window)), L"--files-from"}, *files, start);
}

PipeReply requestCore(std::string_view command, const StartProcess& start, std::wstring_view pipe) {
    const auto deadline = std::chrono::steady_clock::now() + 3s;
    const auto request = [&] {
        return pipeRequest(command, Json::Object{},
            std::chrono::duration_cast<std::chrono::milliseconds>(deadline - std::chrono::steady_clock::now()), pipe);
    };
    auto reply = request();
    constexpr std::string_view missingPipe = "pipe.transport (2)";
    if (reply.ok || reply.error != missingPipe || command == "quit") return reply;

    std::string error;
    if (!start(L"mt-core.exe", {}, error)) return {false, {}, error};
    while (reply.error == missingPipe && std::chrono::steady_clock::now() < deadline) {
        reply = request();
        if (!reply.ok && reply.error == missingPipe) {
            std::this_thread::sleep_until(std::min(deadline, std::chrono::steady_clock::now() + 25ms));
        }
    }
    if (reply.error == missingPipe) return {false, {}, "cli.error.core_timeout"};
    return reply;
}

}
