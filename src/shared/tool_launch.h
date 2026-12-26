#pragma once

#include "actions.h"
#include "win_handle.h"

#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace mt {

struct ToolInfo {
    std::string_view id;
    ContextKind context = ContextKind::None;
    bool anywhere = false;
    bool window = true;
};

struct ToolTarget {
    std::vector<std::wstring> files;
    std::string text;
    HWND window = nullptr;
};

std::span<const ToolInfo> toolWindows();
const ToolInfo* findToolWindow(std::string_view action);
std::wstring_view toolLibrary(std::string_view action);

bool isToolAction(std::string_view action);
ToolTarget toolTarget(std::string_view action, const ActionContext& context, HWND window);
Json toolJob(const ToolTarget& target, const Json& params);
std::vector<std::wstring> toolArguments(std::string_view action, const Json& params, DWORD after);
std::vector<std::wstring> toolWindowArguments(const ToolInfo& tool, HWND window);
WinHandle launchTool(std::string_view action, const Json& params, DWORD after, std::string* error, const ToolTarget& target = {});

}
