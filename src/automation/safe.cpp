#include "run.h"

#include "shared/process_launch.h"
#include "shared/strings.h"

#include <bcrypt.h>

#include <algorithm>
#include <array>

namespace mt {

bool allowedForTrigger(std::string_view id) {
    constexpr std::string_view actions[]{
        "auto.notice", "file.convert", "archive.create", "archive.extract", "media.transcribe",
        "pdf.merge", "pdf.pictures", "pdf.split", "pdf.extract", "pdf.rotate", "pdf.compress", "pdf.images",
        "pdf.watermark", "pdf.number", "pdf.protect", "pdf.unprotect", "pdf.repair", "pdf.ocr",
        "image.resize", "image.compress", "image.rotate", "image.crop", "image.watermark", "image.join",
        "image.clean", "image.background", "image.text",
        "video.compress", "video.trim", "video.mute", "video.speed", "video.frames", "video.rotate",
        "video.join", "video.subtitles", "audio.normalize", "audio.trim", "audio.speed"
    };
    return isUserAction(id) || std::ranges::find(actions, id) != std::end(actions);
}

std::string commandHash(const Command& command) {
    Json::Array arguments, types;
    for (const auto& arg : command.arguments) arguments.emplace_back(arg);
    for (const auto& type : command.fileTypes) types.emplace_back(type);
    auto bytes = dumpJson(Json::Object{
        {"id", command.id}, {"title", command.title}, {"accepts", static_cast<int>(command.accepts)}, {"types", std::move(types)},
        {"program", wideToUtf8(command.program).value_or("")}, {"arguments", std::move(arguments)},
        {"folder", wideToUtf8(command.folder).value_or("")}, {"window", command.window}, {"together", command.together},
        {"result", static_cast<int>(command.result)}, {"seconds", command.seconds}
    });
    std::array<UCHAR, 32> digest{};
    if (BCryptHash(BCRYPT_SHA256_ALG_HANDLE, nullptr, 0, reinterpret_cast<PUCHAR>(bytes.data()),
        static_cast<ULONG>(bytes.size()), digest.data(), static_cast<ULONG>(digest.size())) < 0) return {};
    constexpr char hex[] = "0123456789abcdef";
    std::string result;
    for (const auto byte : digest) {
        result += hex[byte >> 4];
        result += hex[byte & 15];
    }
    return result;
}

std::string triggerCommandLine(const Command& command) {
    auto line = quoteArgument(command.program);
    for (const auto& arg : command.arguments) line += L" " + quoteArgument(utf8ToWide(arg).value_or(L""));
    return wideToUtf8(line).value_or("");
}

bool triggerHasParams(const ActionInfo& info, const Json& params) {
    if (info.id == "file.convert") {
        const auto to = asciiLower(params["to"].asString());
        if (to.empty() || to.size() > 8 || !std::ranges::all_of(to, [](char ch) {
            return (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9');
        })) return false;
    }
    return std::ranges::all_of(info.params, [&](const ActionParam& param) {
        const auto& value = params[param.id];
        if (param.secret && !value.isNull()) return false;
        if (param.secret && param.required) return false;
        if (!value.isNull() && !validParam(param, value)) return false;
        if (!param.required) return true;
        if (!param.visibleWhen.empty()) {
            const auto equals = param.visibleWhen.find('=');
            if (equals != std::string::npos && params[param.visibleWhen.substr(0, equals)].asString() != param.visibleWhen.substr(equals + 1))
                return true;
        }
        const auto& selected = value.isNull() ? param.defaultValue : value;
        if (selected.isNull()) return false;
        if (param.type == "string" || param.type == "choice")
            return selected.isString() && selected.asString().find_first_not_of(" \r\n\t") != std::string::npos;
        if (param.type == "int") return selected.isInt();
        if (param.type == "number") return selected.isNumber();
        if (param.type == "bool") return selected.isBool();
        return true;
    });
}

void registerTriggerActions(ActionRegistry& registry, const Automations& automations) {
    registerUserActions(registry, automations);
    registry.add({.id = "auto.notice", .params = {{.id = "message", .type = "string", .required = true}}, .icon = "ui.info"},
        [](const auto&, const auto&) { return ActionResult{.ok = true}; });
}

std::string triggerProblem(const Trigger& trigger, const Automations& automations, const ActionRegistry& registry) {
    const auto* info = registry.find(trigger.action);
    if (!info || !allowedForTrigger(trigger.action)) return "auto.triggers.action";
    const auto command = std::ranges::find(automations.commands, trigger.action, &Command::id);
    if (command != automations.commands.end() && (command->result == CommandResult::Copy || command->result == CommandResult::Replace))
        return "auto.triggers.action";
    if (const auto chain = std::ranges::find(automations.chains, trigger.action, &Chain::id); chain != automations.chains.end()) {
        for (const auto& step : chain->steps) {
            const auto* item = registry.find(step.action);
            if (!item || !allowedForTrigger(step.action) || isUserAction(step.action) || !triggerHasParams(*item, step.params))
                return "auto.triggers.params";
        }
    }
    const bool suppliesFiles = trigger.kind == TriggerKind::Folder || (trigger.kind == TriggerKind::Device && trigger.arrive);
    if (info->accepts == ContextKind::Text || (info->accepts == ContextKind::Files && !suppliesFiles)) return "auto.triggers.event";
    if (!triggerHasParams(*info, trigger.params)) return "auto.triggers.params";
    if (command != automations.commands.end()) {
        const auto hash = commandHash(*command);
        if (hash.empty() || trigger.commandHash != hash) return "auto.triggers.command_changed";
    }
    return {};
}

}
