#include "items.h"

#include "convert/convert.h"
#include "shared/strings.h"
#include "shared/i18n.h"
#include "shared/ipc.h"
#include "shared/modules.h"

#include <algorithm>

namespace mt::automation {
namespace {

struct Known {
    Automations automations = loadAutomations();
    ActionRegistry registry;

    Known() {
        registerFileActions(registry);
        registerTriggerActions(registry, automations);
    }
    const Command* command(std::string_view id) const {
        const auto found = std::ranges::find(automations.commands, id, &Command::id);
        return found == automations.commands.end() ? nullptr : &*found;
    }
};

void checkTrigger(const Json& item) {
    const auto trigger = single("triggers", item).triggers.front();
    const Known known;
    const auto problem = triggerProblem(trigger, known.automations, known.registry);
    if (!problem.empty() && (trigger.enabled || problem != "auto.triggers.command_changed")) throw web::ToolError(problem);
}

Json actions(const Json&, web::Call&) {
    const Known known;
    Json::Array list;
    for (const auto* info : known.registry.all()) {
        if (!allowedForTrigger(info->id) || info->accepts == ContextKind::Text || (!isUserAction(info->id) && !moduleInstalled(info->id)) ||
            std::ranges::any_of(info->params, [](const ActionParam& param) { return param.secret && param.required; })) continue;
        const auto* command = known.command(info->id);
        if (command && (command->result == CommandResult::Copy || command->result == CommandResult::Replace)) continue;
        auto action = describe(*info);
        action["icon"] = info->icon.empty() ? info->id : info->icon;
        action["line"] = command ? triggerCommandLine(*command) : "";
        action["folder"] = command ? wideToUtf8(command->folder).value_or("") : "";
        action["hash"] = command ? commandHash(*command) : "";
        list.push_back(std::move(action));
    }
    return Json::Object{{"actions", std::move(list)}, {"targets", targetFormats()}};
}

Json states(const Json&, web::Call&) {
    const auto reply = pipeRequest("trigger_state");
    Json::Object list;
    for (const auto& [id, state] : reply.payload.asObject()) {
        const auto& error = state["limited"].asBool() ? std::string("auto.triggers.limit") : state["lastError"].asString();
        list.emplace_back(id, Json::Object{{"last", state["lastStart"]}, {"error", error.empty() ? "" : tr(error)}});
    }
    return Json::Object{{"core", reply.ok}, {"states", std::move(list)}};
}

Json run(const Json& input, std::string_view type) {
    const auto reply = pipeRequest(type, Json::Object{{"id", input["id"]}, {"count", input["count"]}});
    if (!reply.ok) throw web::ToolError(reply.error.starts_with("pipe.") ? "auto.triggers.offline" : reply.error);
    return reply.payload;
}

}

void addTriggers(web::Module& module) {
    addItemOperations(module, {"auto.triggers", "triggers", checkTrigger, newTriggerId});
    module.operations.erase("auto.triggers.export");
    module.operations.erase("auto.triggers.import");
    module.operations["auto.triggers.list"] = [](const Json&, web::Call&) -> Json { return Json::Object{{"items", itemsOf("triggers")}}; };
    module.operations["auto.triggers.actions"] = actions;
    module.operations["auto.triggers.states"] = states;
    module.operations["auto.triggers.preview"] = [](const Json& input, web::Call&) { return run(input, "trigger_preview"); };
    module.operations["auto.triggers.run"] = [](const Json& input, web::Call&) { return run(input, "trigger_run"); };
}

}
