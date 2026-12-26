#pragma once

#include "automation.h"

#include <optional>

namespace mt {

struct ChainProblem {
    int step = 0;
    std::string key, detail;
};

struct CommandLine {
    std::vector<std::wstring> arguments;
    std::filesystem::path folder;
};

std::string outputType(std::string_view action, const Json& params, std::string_view input);
std::optional<ChainProblem> chainProblem(const Chain& chain, const ActionRegistry& registry);
bool validParam(const ActionParam& param, const Json& value);
bool chainStepAllowed(const ActionInfo& info, ContextKind accepts);

std::optional<CommandLine> commandLine(const Command& command, const ActionContext& context, std::string* errorKey = nullptr);
bool copyAnswer(std::string_view text);
ActionResult runCommand(const Command& command, const ActionContext& context);
void registerUserActionsHere(ActionRegistry& registry, void (*textActions)(ActionRegistry&));
ActionResult runTextChain(const Chain& chain, const ActionRegistry& registry, const ActionContext& context);

}
