#pragma once

#include "shared/actions.h"

namespace mt {

using ToolHandler = std::function<ActionResult(std::string_view id, const ActionContext& context, const Json& params)>;

void setToolHandler(std::string_view group, ToolHandler handler);
ActionResult runTool(std::string_view id, const ActionContext& context, const Json& params);

struct Tool {
    std::string id;
    std::vector<std::string> keywords;
    std::vector<std::string> fileTypes;
    std::vector<ActionParam> params;
    std::vector<std::string> engines;
    bool form = false;
    bool together = false;
    int minItems = 1;
};

void addTool(ActionRegistry& registry, Tool tool);
void registerTools(ActionRegistry& registry);
void registerArchiveTools(ActionRegistry& registry);
void registerPdfTools(ActionRegistry& registry);
void registerImageTools(ActionRegistry& registry);
void registerMediaTools(ActionRegistry& registry);

}
