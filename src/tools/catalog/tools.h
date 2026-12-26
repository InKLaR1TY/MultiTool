#pragma once

#include "shared/actions.h"

#include <string>
#include <vector>

namespace mt {

struct ToolEntry {
    std::string id;
    std::vector<std::string> keywords;
    std::vector<ActionParam> params;
    std::vector<std::string> fileTypes;
};

std::vector<ToolEntry> fileTools();
std::vector<ToolEntry> systemTools();
std::vector<ToolEntry> devTools();
std::vector<ToolEntry> helperTools();
std::vector<ToolEntry> snippetTools();
std::vector<ToolEntry> automationTools();

void registerToolWindows(ActionRegistry& registry);

}
