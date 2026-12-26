#include "elevated.h"
#include "privileged.h"

#include "shared/elevated.h"

#include <algorithm>

namespace mt::system {
namespace {

using Privileged = Json (*)(const Json& input);

constexpr std::pair<std::string_view, Privileged> operations[] = {
    {"system.hosts.write", writeHosts},
    {"system.environment.write", writeMachineVariable},
    {"system.startup.switch", switchMachineStartup},
    {"system.wifi.key", readWifiKey},
};

}

void onlyFields(const Json& input, std::initializer_list<std::string_view> names) {
    if (!input.isObject() || input.asObject().size() != names.size() || !std::ranges::all_of(names, [&](std::string_view name) { return input.find(name) != nullptr; }))
        throw web::ToolError("tools.error.input");
}

Json elevate(HWND owner, std::string_view operation, Json input) {
    std::string error;
    const Json request = Json::Object{{"operation", operation}, {"input", std::move(input)}};
    if (processElevated()) return applyElevated(request);
    auto reply = elevatedExchange(request, elevatedTools(owner), error);
    if (!error.empty()) throw web::ToolError(error);
    if (!reply["ok"].asBool()) throw web::ToolError(reply["key"].asString(), reply["detail"].asString());
    return std::move(reply["data"]);
}

void settle(const std::function<void()>& work, const std::function<bool()>& reached) {
    try {
        work();
    } catch (const web::ToolError& error) {
        if (error.key != "tools.elevated.failed" || !reached()) throw;
    }
}

Json applyElevated(const Json& request) {
    onlyFields(request, {"operation", "input"});
    const auto found = std::ranges::find(operations, std::string_view(request["operation"].asString()), &std::pair<std::string_view, Privileged>::first);
    if (found == std::end(operations)) throw web::ToolError("tools.error.unknown");
    return found->second(request["input"]);
}

void addElevated(web::Module& module) {
    module.operations["elevated.apply"] = [](const Json& input, web::Call&) { return applyElevated(input); };
}

}
