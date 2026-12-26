#pragma once

#include "shared/actions.h"
#include "shared/settings.h"

#include <optional>
#include <string>
#include <vector>

namespace mt {

inline constexpr std::wstring_view automationsName = L"automations.json";
inline constexpr std::size_t maxChains = 100, maxCommands = 100, maxTriggers = 50, maxSteps = 20;

struct ChainStep {
    std::string action;
    Json params;
};

struct Chain {
    std::string id, title;
    ContextKind accepts = ContextKind::Files;
    std::vector<ChainStep> steps;
};

enum class CommandResult { None, Replace, Copy, Notice };

struct Command {
    std::string id, title;
    ContextKind accepts = ContextKind::None;
    std::vector<std::string> fileTypes;
    std::wstring program;
    std::vector<std::string> arguments;
    std::wstring folder;
    bool window = true;
    bool together = false;
    CommandResult result = CommandResult::None;
    int seconds = 60;
};

enum class TriggerKind { Folder, Time, Device };

struct Trigger {
    std::string id, title, action;
    Json params;
    bool enabled = false;
    TriggerKind kind = TriggerKind::Folder;
    std::wstring path;
    bool subfolders = false;
    std::vector<std::string> types;
    int minute = 0;
    std::vector<int> days;
    bool arrive = true;
    std::string device, label, commandHash;
};

bool allowedForTrigger(std::string_view id);
std::string commandHash(const Command& command);
std::string triggerCommandLine(const Command& command);
bool triggerHasParams(const ActionInfo& info, const Json& params);

struct Automations {
    std::vector<Chain> chains;
    std::vector<Command> commands;
    std::vector<Trigger> triggers;
};

void registerTriggerActions(ActionRegistry& registry, const Automations& automations);
std::string triggerProblem(const Trigger& trigger, const Automations& automations, const ActionRegistry& registry);

struct AutomationProblem {
    std::string key, id;
};

bool throughShell(const std::filesystem::path& program);
bool isUserAction(std::string_view id);
std::string newUserId();
std::string newTriggerId();

std::optional<Automations> readAutomations(const Json& json, AutomationProblem* problem = nullptr);
Document loadAutomationDocument();
Automations loadAutomations();
bool updateAutomations(const JsonChange& change, std::string* error = nullptr);

struct UserHandlers {
    std::function<ActionResult(const Chain&, const ActionContext&, const Json&)> chain;
    std::function<ActionResult(const Command&, const ActionContext&, const Json&)> command;
};

void registerUserActions(ActionRegistry& registry, const Automations& automations, const UserHandlers& handlers = {});

}
