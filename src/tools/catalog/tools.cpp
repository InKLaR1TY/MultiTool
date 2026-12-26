#include "tools.h"
#include "shared/tool_launch.h"

#include <stdexcept>

namespace mt {

void registerToolWindows(ActionRegistry& registry) {
    for (const auto group : {fileTools, systemTools, devTools, helperTools, snippetTools, automationTools}) {
        for (auto& entry : group()) {
            const auto* tool = findToolWindow(entry.id);
            if (!tool) throw std::invalid_argument("Unknown tool window");
            ActionInfo info;
            info.id = info.icon = std::move(entry.id);
            info.keywords = std::move(entry.keywords);
            info.params = std::move(entry.params);
            info.fileTypes = std::move(entry.fileTypes);
            info.accepts = tool->anywhere ? ContextKind::None : tool->context;
            info.minItems = info.accepts == ContextKind::Files ? 1 : 0;
            info.host = "tools";
            info.result = "none";
            info.ui = tool->window ? "window" : "none";
            info.batch = "all";
            registry.add(std::move(info), [](const ActionContext&, const Json&) { return ActionResult{false, {}, "error.action.context", {}}; });
        }
    }
}

}
