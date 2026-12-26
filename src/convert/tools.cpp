#include "tools.h"

#include <map>

namespace mt {
namespace {

std::map<std::string, ToolHandler, std::less<>>& handlers() {
    static std::map<std::string, ToolHandler, std::less<>> items;
    return items;
}

ActionResult failed(std::string key) {
    ActionResult result;
    result.errorKey = std::move(key);
    return result;
}

}

void setToolHandler(std::string_view group, ToolHandler handler) {
    handlers().insert_or_assign(std::string(group), std::move(handler));
}

ActionResult runTool(std::string_view id, const ActionContext& context, const Json& params) {
    const auto handler = handlers().find(id.substr(0, id.find('.')));
    if (handler == handlers().end()) return failed("error.action.unknown");
    return handler->second(id, context, params);
}

void addTool(ActionRegistry& registry, Tool tool) {
    ActionInfo info;
    info.id = std::move(tool.id);
    info.keywords = std::move(tool.keywords);
    info.accepts = ContextKind::Files;
    info.fileTypes = std::move(tool.fileTypes);
    info.minItems = tool.minItems;
    info.params = std::move(tool.params);
    info.host = "worker";
    info.result = "files";
    info.icon = info.id;
    info.engines = std::move(tool.engines);
    info.ui = tool.form ? "form" : "none";
    info.batch = tool.together ? "all" : "each";
    registry.add(info, [id = info.id](const ActionContext& context, const Json& params) { return runTool(id, context, params); });
}

void registerTools(ActionRegistry& registry) {
    registerArchiveTools(registry);
    registerPdfTools(registry);
    registerImageTools(registry);
    registerMediaTools(registry);
}

}
