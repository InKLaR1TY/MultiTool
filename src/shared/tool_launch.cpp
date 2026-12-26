#include "tool_launch.h"

#include "job_file.h"
#include "paths.h"
#include "process_launch.h"
#include "strings.h"

#include <algorithm>

namespace mt {
namespace {

constexpr auto none = ContextKind::None;
constexpr auto text = ContextKind::Text;
constexpr auto files = ContextKind::Files;

constexpr ToolInfo tools[] = {
    {"file.rename", files},
    {"file.duplicates", files, true},
    {"file.large", files, true},
    {"file.empty_folders", files, true},
    {"file.disk", files, true},
    {"file.verify", files},
    {"file.split", files},
    {"file.join", files},
    {"file.dates", files},
    {"file.lockers", files},
    {"file.paths", files},
    {"file.listing", files},
    {"file.sort", files},
    {"file.rules", none},
    {"file.encrypt", files},
    {"file.decrypt", files},
    {"file.clean_temp", none},
    {"window.topmost", none, false, false},
    {"window.opacity", none},
    {"window.zone", none},
    {"window.monitor", none, false, false},
    {"system.awake", none, false, false},
    {"system.shutdown", none},
    {"system.audio", none},
    {"system.volume", none},
    {"system.mic_mute", none, false, false},
    {"system.processes", none},
    {"system.ports", none},
    {"system.startup", none},
    {"system.environment", none},
    {"system.hosts", none},
    {"system.info", none},
    {"system.network", none},
    {"system.wifi", none},
    {"dev.json", text},
    {"dev.xml", text},
    {"dev.sql", text},
    {"dev.encode", text},
    {"dev.jwt", text},
    {"dev.uuid", none},
    {"dev.password", none},
    {"dev.hash", text},
    {"dev.time", text},
    {"dev.cron", text},
    {"dev.radix", text},
    {"dev.color", text},
    {"dev.markdown", text},
    {"dev.server", files, true},
    {"dev.http", none},
    {"help.calc", none},
    {"help.units", none},
    {"help.currency", none},
    {"help.dates", none},
    {"help.timer", none},
    {"help.stopwatch", none},
    {"help.pomodoro", none},
    {"help.reminders", none},
    {"help.notes", none},
    {"help.qr", text},
    {"help.random", none},
    {"text.autolayout", none, false, false},
    {"auto.chains", none},
    {"auto.commands", none},
    {"auto.triggers", none},
    {"media.download", text, true},
    {"text.snippets", none},
    {"text.snippet_add", text},
};

}

std::span<const ToolInfo> toolWindows() { return tools; }

const ToolInfo* findToolWindow(std::string_view action) {
    const auto found = std::ranges::find(tools, action, &ToolInfo::id);
    return found == std::end(tools) ? nullptr : found;
}

std::wstring_view toolLibrary(std::string_view action) {
    if (action.starts_with("file.")) return L"mt-files.dll";
    if (action.starts_with("window.") || action.starts_with("system.")) return L"mt-system.dll";
    if (action.starts_with("dev.")) return L"mt-dev.dll";
    if (action.starts_with("auto.") || action.starts_with("media.") || action == "text.autolayout") return L"mt-automation.dll";
    return L"mt-helpers.dll";
}

bool isToolAction(std::string_view action) {
    return action.starts_with("screen.") || action.starts_with("clip.") || findToolWindow(action);
}

ToolTarget toolTarget(std::string_view action, const ActionContext& context, HWND window) {
    ToolTarget target{{}, {}, window};
    const auto* tool = findToolWindow(action);
    if (!tool || tool->context != context.kind) return target;
    target.files = context.files;
    target.text = context.text;
    return target;
}

Json toolJob(const ToolTarget& target, const Json& params) {
    Json::Array names;
    for (const auto& file : target.files) if (auto name = wideToUtf8(file)) names.emplace_back(std::move(*name));
    const bool given = params.isObject() && !params.asObject().empty();
    if (names.empty() && target.text.empty() && !given) return {};
    return Json::Object{{"files", std::move(names)}, {"text", target.text}, {"params", given ? params : Json(Json::Object{})}};
}

std::vector<std::wstring> toolArguments(std::string_view action, const Json& params, DWORD after) {
    std::vector<std::wstring> arguments{L"--action", utf8ToWide(action).value_or(L"")};
    for (const auto name : {"delay", "format", "owner", "front", "sequence"}) {
        const auto& value = params[name];
        const auto written = value.isString() ? value.asString() : value.isNull() ? std::string() : std::to_string(value.asInt());
        if (written.empty()) continue;
        arguments.push_back(L"--" + utf8ToWide(name).value_or(L""));
        arguments.push_back(utf8ToWide(written).value_or(L""));
    }
    if (after) arguments.insert(arguments.end(), {L"--after", std::to_wstring(after)});
    return arguments;
}

std::vector<std::wstring> toolWindowArguments(const ToolInfo& tool, HWND window) {
    std::vector<std::wstring> arguments{tool.window ? L"--tool" : L"--run", utf8ToWide(tool.id).value_or(L"")};
    if (window) arguments.insert(arguments.end(), {L"--window", std::to_wstring(reinterpret_cast<UINT_PTR>(window))});
    return arguments;
}

WinHandle launchTool(std::string_view action, const Json& params, DWORD after, std::string* error, const ToolTarget& target) {
    std::wstring_view program = action.starts_with("clip.") ? L"mt-clip.exe" : L"mt-screen.exe";
    std::vector<std::wstring> arguments;
    std::filesystem::path job;
    if (const auto* tool = findToolWindow(action)) {
        program = L"mt-tools.exe";
        arguments = toolWindowArguments(*tool, target.window);
        if (const auto data = toolJob(target, params); tool->window && !data.isNull()) {
            job = writeJobFile(data, error);
            if (job.empty()) return {};
            arguments.insert(arguments.end(), {L"--job", job.native()});
        }
    } else {
        arguments = toolArguments(action, params, after);
    }
    auto process = launchProcess(executableDir() / program, arguments, error);
    if (process) AllowSetForegroundWindow(GetProcessId(process.get()));
    else if (!job.empty()) DeleteFileW(job.c_str());
    return process;
}

}
