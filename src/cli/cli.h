#pragma once
#include "shared/actions.h"
#include "shared/ipc.h"

#include <filesystem>
#include <iosfwd>
#include <span>

namespace mt {

using StartProcess = std::function<bool(std::wstring_view, const std::vector<std::wstring>&, std::string&)>;
using CoreRequest = std::function<PipeReply(std::string_view)>;

int runCli(std::span<const std::wstring_view> args, const ActionRegistry& actions,
    const std::filesystem::path& data, const StartProcess& start, const CoreRequest& request,
    std::istream& input, std::ostream& output, std::ostream& errors);
PipeReply requestCore(std::string_view command, const StartProcess& start, std::wstring_view pipe = {});
enum class Completion { Started, Finished };

ActionResult queueConversion(const ActionContext& context, const Json& params,
    const std::filesystem::path& data, const StartProcess& start, Completion completion);
ActionResult queueJob(std::string_view action, const ActionContext& context, const Json& params,
    const std::filesystem::path& data, const StartProcess& start, Completion completion);
ActionResult openToolWindow(std::string_view action, const ActionContext& context, const Json& params,
    const std::filesystem::path& data, const StartProcess& start);
ActionResult openFileMenu(const ActionContext& context, std::wstring_view style, POINT cursor, HWND window,
    const std::filesystem::path& data, const StartProcess& start);

}
