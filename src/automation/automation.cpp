#include "automation.h"

#include "shared/i18n.h"
#include "shared/modules.h"
#include "shared/strings.h"

#include <objbase.h>

#include <algorithm>
#include <array>
#include <cstdio>
#include <set>

namespace mt {
namespace {

constexpr std::string_view prefix = "user.";
constexpr std::size_t maxTitle = 80, maxArguments = 64, maxText = 4000;

struct Broken {
    std::string key;
};

[[noreturn]] void broken(std::string_view key) { throw Broken{"automation.error." + std::string(key)}; }

bool hasExtension(const std::filesystem::path& file, std::initializer_list<std::wstring_view> extensions) {
    const auto own = file.extension().native();
    return std::ranges::any_of(extensions, [&](std::wstring_view extension) { return equalsIgnoreCase(own, extension); });
}

bool hexId(std::string_view id) {
    return id.size() == 8 && std::ranges::all_of(id, [](char ch) { return (ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f'); });
}

std::string randomId() {
    GUID guid{};
    if (FAILED(CoCreateGuid(&guid))) throw std::runtime_error("automation.id");
    std::array<char, 9> text{};
    std::snprintf(text.data(), text.size(), "%08x", static_cast<unsigned>(guid.Data1));
    return text.data();
}

std::string textOf(const Json& value, std::string_view key, std::size_t limit, bool required) {
    if (value.isNull() && !required) return {};
    if (!value.isString() || value.asString().size() > limit || value.asString().find('\0') != std::string::npos ||
        (required && value.asString().find_first_not_of(" \t\r\n") == std::string::npos)) broken(key);
    return value.asString();
}

std::wstring wideOf(const Json& value, std::string_view key, bool required) {
    const auto wide = utf8ToWide(textOf(value, key, maxText, required));
    if (!wide) broken(key);
    return *wide;
}

bool flag(const Json& value, bool usual) {
    if (value.isNull()) return usual;
    if (!value.isBool()) broken("value");
    return value.asBool();
}

ContextKind kindOf(const Json& value) {
    if (value == Json("files")) return ContextKind::Files;
    if (value == Json("text")) return ContextKind::Text;
    if (value == Json("none")) return ContextKind::None;
    broken("accepts");
}

std::vector<std::string> typesOf(const Json& value) {
    std::vector<std::string> types;
    if (value.isNull()) return types;
    if (!value.isArray() || value.asArray().size() > 200) broken("types");
    for (const auto& item : value.asArray()) {
        const auto type = asciiLower(textOf(item, "types", 16, true));
        if (type.find_first_of("\\/:*?\"<>|. ") != std::string::npos) broken("types");
        types.push_back(type);
    }
    return types;
}

Json paramsOf(const Json& value) {
    if (value.isNull()) return Json::Object{};
    if (!value.isObject()) broken("params");
    return value;
}

std::string userId(const Json& value) {
    const auto id = textOf(value, "id", 32, true);
    if (!isUserAction(id)) broken("id");
    return id;
}

Chain chainFrom(const Json& json) {
    Chain chain{userId(json["id"]), textOf(json["title"], "title", maxTitle * 4, true), kindOf(json["accepts"])};
    if (chain.accepts == ContextKind::None) broken("accepts");
    const auto& steps = json["steps"];
    if (!steps.isArray() || steps.asArray().empty() || steps.asArray().size() > maxSteps) broken("steps");
    for (const auto& step : steps.asArray()) {
        const auto action = textOf(step["action"], "steps", 64, true);
        if (isUserAction(action)) broken("nested");
        chain.steps.push_back({action, paramsOf(step["params"])});
    }
    return chain;
}

CommandResult resultOf(const Json& value) {
    if (value.isNull() || value == Json("none")) return CommandResult::None;
    if (value == Json("replace")) return CommandResult::Replace;
    if (value == Json("copy")) return CommandResult::Copy;
    if (value == Json("notice")) return CommandResult::Notice;
    broken("result");
}

Command commandFrom(const Json& json) {
    Command command{userId(json["id"]), textOf(json["title"], "title", maxTitle * 4, true), kindOf(json["accepts"]), typesOf(json["fileTypes"])};
    command.program = wideOf(json["program"], "program", true);
    if (!isLocalPath(command.program) || !hasExtension(command.program, {L".exe", L".com", L".bat", L".cmd"})) broken("program");
    const auto& arguments = json["arguments"];
    if (!arguments.isNull() && (!arguments.isArray() || arguments.asArray().size() > maxArguments)) broken("arguments");
    for (const auto& item : arguments.asArray()) {
        auto argument = textOf(item, "arguments", maxText, false);
        if (argument != "{files}" && argument.find("{files}") != std::string::npos) broken("arguments");
        if (throughShell(command.program) && argument.find("{text}") != std::string::npos) broken("shell_text");
        if (throughShell(command.program) && argument.find('"') != std::string::npos && argument.find('{') != std::string::npos) broken("shell_quote");
        command.arguments.push_back(std::move(argument));
    }
    command.folder = wideOf(json["folder"], "folder", false);
    if (!command.folder.empty() && !isLocalPath(command.folder)) broken("folder");
    command.window = flag(json["window"], true);
    command.together = flag(json["together"], false);
    command.result = resultOf(json["result"]);
    if (command.result == CommandResult::Replace && command.accepts != ContextKind::Text) broken("result");
    if (command.window && command.result != CommandResult::None) broken("window_result");
    const auto& seconds = json["seconds"];
    if (!seconds.isNull() && (!seconds.isInt() || seconds.asInt() < 1 || seconds.asInt() > 86400)) broken("seconds");
    command.seconds = static_cast<int>(seconds.asInt(60));
    return command;
}

int minuteOf(const Json& value) {
    const auto text = textOf(value, "time", 5, true);
    const auto digit = [&](std::size_t at) { return text[at] >= '0' && text[at] <= '9' ? text[at] - '0' : 100; };
    if (text.size() != 5 || text[2] != ':') broken("time");
    const int hour = digit(0) * 10 + digit(1), minute = digit(3) * 10 + digit(4);
    if (hour > 23 || minute > 59) broken("time");
    return hour * 60 + minute;
}

Trigger triggerFrom(const Json& json) {
    Trigger trigger;
    trigger.id = textOf(json["id"], "id", 32, true);
    if (!hexId(trigger.id)) broken("id");
    trigger.title = textOf(json["title"], "title", maxTitle * 4, false);
    trigger.action = textOf(json["action"], "action", 64, true);
    trigger.params = paramsOf(json["params"]);
    trigger.enabled = flag(json["enabled"], false);
    trigger.commandHash = textOf(json["commandHash"], "commandHash", 64, false);
    if (!trigger.commandHash.empty() && (trigger.commandHash.size() != 64 ||
        !std::ranges::all_of(trigger.commandHash, [](char ch) { return (ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f'); })))
        broken("commandHash");
    if (json["kind"] == Json("folder")) {
        const auto& folder = json["folder"];
        trigger.path = wideOf(folder["path"], "path", true);
        if (!isLocalPath(trigger.path)) broken("path");
        trigger.subfolders = flag(folder["subfolders"], false);
        trigger.types = typesOf(folder["types"]);
    } else if (json["kind"] == Json("time")) {
        trigger.kind = TriggerKind::Time;
        const auto& time = json["time"];
        trigger.minute = minuteOf(time["at"]);
        if (!time["days"].isArray() || time["days"].asArray().empty() || time["days"].asArray().size() > 7) broken("days");
        for (const auto& day : time["days"].asArray()) {
            if (!day.isInt() || day.asInt() < 1 || day.asInt() > 7 || std::ranges::find(trigger.days, static_cast<int>(day.asInt())) != trigger.days.end()) broken("days");
            trigger.days.push_back(static_cast<int>(day.asInt()));
        }
        std::ranges::sort(trigger.days);
    } else if (json["kind"] == Json("device")) {
        trigger.kind = TriggerKind::Device;
        const auto& device = json["device"];
        const auto event = textOf(device["event"], "device", 16, true);
        trigger.device = textOf(device["type"], "device", 16, true);
        if ((event != "arrive" && event != "remove") || trigger.device != "disk") broken("device");
        trigger.arrive = event == "arrive";
        trigger.label = textOf(device["label"], "device", maxTitle * 4, false);
    } else broken("kind");
    return trigger;
}

template<class Item, class Read>
void readList(const Json& list, std::size_t limit, std::vector<Item>& items, std::set<std::string>& ids, std::string& current, Read read) {
    if (list.isNull()) return;
    if (!list.isArray() || list.asArray().size() > limit) broken("count");
    for (const auto& json : list.asArray()) {
        current = json["id"].isString() ? json["id"].asString() : std::string{};
        if (!json.isObject()) broken("value");
        items.push_back(read(json));
        if (!ids.insert(items.back().id).second) broken("id");
    }
    current.clear();
}

ActionResult unavailable() {
    ActionResult result;
    result.errorKey = "error.action.unknown";
    return result;
}

}

bool throughShell(const std::filesystem::path& program) {
    return equalsIgnoreCase(program.filename().native(), L"cmd.exe") || hasExtension(program, {L".bat", L".cmd"});
}

bool isUserAction(std::string_view id) { return id.starts_with(prefix) && hexId(id.substr(prefix.size())); }

std::string newUserId() { return std::string(prefix) + randomId(); }

std::string newTriggerId() { return randomId(); }

std::optional<Automations> readAutomations(const Json& json, AutomationProblem* problem) {
    std::string current;
    try {
        if (!json.isObject()) broken("value");
        Automations result;
        std::set<std::string> ids;
        readList(json["chains"], maxChains, result.chains, ids, current, chainFrom);
        readList(json["commands"], maxCommands, result.commands, ids, current, commandFrom);
        readList(json["triggers"], maxTriggers, result.triggers, ids, current, triggerFrom);
        return result;
    } catch (const Broken& failure) {
        if (problem) *problem = {failure.key, current};
        return std::nullopt;
    }
}

Document loadAutomationDocument() {
    return loadDocument(automationsName, [](const Json& json) { return readAutomations(json).has_value(); });
}

Automations loadAutomations() {
    const auto document = loadAutomationDocument();
    return document.value ? readAutomations(*document.value).value_or(Automations{}) : Automations{};
}

bool updateAutomations(const JsonChange& change, std::string* error) {
    const JsonCheck usable = [](const Json& json) { return readAutomations(json).has_value(); };
    const DocumentLock lock(automationsName);
    auto document = loadDocument(automationsName, usable);
    if (!document.value && !document.missing) {
        if (error) *error = document.error;
        return false;
    }
    Json root = document.value ? std::move(*document.value) : Json(Json::Object{{"version", 1}});
    change(root);
    if (AutomationProblem problem; !readAutomations(root, &problem)) {
        if (error) *error = problem.key;
        return false;
    }
    return lock.write(root, error, usable);
}

void registerUserActions(ActionRegistry& registry, const Automations& automations, const UserHandlers& handlers) {
    const auto add = [&](const std::string& id, const std::string& title, ContextKind accepts, ActionInfo info, ActionHandler handler) {
        info.id = id;
        info.accepts = accepts;
        info.group = "user";
        info.keywords = {title};
        if (info.host.empty()) info.host = accepts == ContextKind::Files ? "worker" : "palette";
        setTitle("action." + id, title);
        registry.add(std::move(info), std::move(handler));
    };
    if (moduleInstalled("auto.chains")) for (const auto& chain : automations.chains) {
        ActionInfo info{.icon = "auto.chains"};
        info.result = chain.accepts == ContextKind::Text ? "replace" : "files";
        info.batch = "all";
        info.minItems = chain.accepts == ContextKind::Files ? 1 : 0;
        add(chain.id, chain.title, chain.accepts, std::move(info), [chain, run = handlers.chain](const ActionContext& context, const Json& params) {
            return run ? run(chain, context, params) : unavailable();
        });
    }
    if (moduleInstalled("auto.commands")) for (const auto& command : automations.commands) {
        ActionInfo info{.icon = "auto.commands"};
        info.fileTypes = command.fileTypes;
        if (command.window) info.host = "palette";
        info.batch = command.together || command.window || command.result == CommandResult::Copy ? "all" : "each";
        info.minItems = command.accepts == ContextKind::Files ? 1 : 0;
        info.result = command.result == CommandResult::Replace ? "replace" : command.result == CommandResult::Copy ? "copy" : command.result == CommandResult::Notice ? "show" : "none";
        add(command.id, command.title, command.accepts, std::move(info), [command, run = handlers.command](const ActionContext& context, const Json& params) {
            return run ? run(command, context, params) : unavailable();
        });
    }
}

}
