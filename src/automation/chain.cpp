#include "run.h"

#include "shared/i18n.h"
#include "shared/strings.h"

#include <algorithm>

namespace mt {
namespace {

const ActionParam* findParam(const ActionInfo& info, std::string_view id) {
    const auto found = std::ranges::find(info.params, id, &ActionParam::id);
    return found == info.params.end() ? nullptr : &*found;
}

std::optional<std::string> paramProblem(const ActionInfo& info, const Json& params) {
    for (const auto& [key, value] : params.asObject()) {
        const auto* param = findParam(info, key);
        if (!param) {
            if (info.id == "file.convert" && key == "to") continue;
            return key;
        }
        if (!validParam(*param, value)) return key;
    }
    for (const auto& param : info.params) {
        const auto& value = params[param.id];
        if (param.required && (value.isNull() || (value.isString() && value.asString().empty()))) return param.id;
    }
    return std::nullopt;
}

bool takes(const ActionInfo& info, std::string_view type) {
    if (info.fileTypes.empty() || type.empty()) return true;
    return std::ranges::any_of(info.fileTypes, [&](const std::string& entry) { return entry == "*" || entry == type; });
}

}

bool validParam(const ActionParam& param, const Json& value) {
    if (param.secret) return false;
    if (param.type == "int") {
        if (!value.isInt()) return false;
        const auto number = static_cast<double>(value.asInt());
        return (!param.min || number >= *param.min) && (!param.max || number <= *param.max);
    }
    if ((param.type == "choice" || param.type == "select") && param.choices.isArray())
        return std::ranges::any_of(param.choices.asArray(), [&](const Json& choice) { return choice == value; });
    if (param.type == "number") return value.isNumber();
    if (param.type == "bool") return value.isBool();
    return value.isString() && value.asString().size() <= 2000;
}

std::string outputType(std::string_view action, const Json& params, std::string_view input) {
    const auto text = [&](std::string_view key, std::string_view usual) {
        const auto& value = params[key].asString();
        return value.empty() ? std::string(usual) : value;
    };
    if (action == "file.convert") return text("to", "");
    if (action == "archive.create") return text("format", "zip");
    if (action == "archive.extract") return {};
    if (action == "pdf.images") return "png";
    if (action == "image.text") return "txt";
    if (action.starts_with("pdf.")) return "pdf";
    if (action == "image.background") return "png";
    if (action == "video.frames") return "jpg";
    if (action.starts_with("video.")) return {};
    if (action == "media.transcribe") return text("result", "txt");
    return std::string(input);
}

bool chainStepAllowed(const ActionInfo& info, ContextKind accepts) {
    if (isUserAction(info.id) || info.accepts != accepts) return false;
    if (std::ranges::any_of(info.params, [](const ActionParam& param) { return param.required && param.secret; })) return false;
    if (accepts == ContextKind::Text) return info.id.starts_with("text.") && info.id != "text.plain_paste" && (info.result == "replace" || info.id.starts_with("text.extract_") || info.id.ends_with("_words"));
    return info.host == "worker" && info.id != "archive.test" && info.id != "archive.lock";
}

std::optional<ChainProblem> chainProblem(const Chain& chain, const ActionRegistry& registry) {
    std::string type;
    for (std::size_t index = 0; index < chain.steps.size(); ++index) {
        const auto& step = chain.steps[index];
        const int number = static_cast<int>(index) + 1;
        const auto* info = registry.find(step.action);
        if (!info || !chainStepAllowed(*info, chain.accepts)) return ChainProblem{number, "automation.error.step_unknown", tr("action." + step.action)};
        if (const auto bad = paramProblem(*info, step.params)) return ChainProblem{number, "automation.error.step_params", *bad};
        if (step.action == "file.convert" && step.params["to"].asString().empty()) return ChainProblem{number, "automation.error.step_params", "to"};
        if (chain.accepts != ContextKind::Files) continue;
        if (!takes(*info, type)) return ChainProblem{number, "automation.error.step_type", type};
        type = outputType(step.action, step.params, type);
    }
    return std::nullopt;
}

void registerUserActionsHere(ActionRegistry& registry, void (*textActions)(ActionRegistry&)) {
    registerUserActions(registry, loadAutomations(), {
        [textActions](const Chain& chain, const ActionContext& context, const Json&) -> ActionResult {
            if (chain.accepts != ContextKind::Text) return {false, {}, "error.action.context", {}};
            ActionRegistry steps;
            textActions(steps);
            return runTextChain(chain, steps, context);
        },
        [](const Command& command, const ActionContext& context, const Json&) { return runCommand(command, context); }});
}

ActionResult runTextChain(const Chain& chain, const ActionRegistry& registry, const ActionContext& context) {
    ActionContext current = context;
    for (std::size_t index = 0; index < chain.steps.size(); ++index) {
        const auto& step = chain.steps[index];
        const auto* info = registry.find(step.action);
        if (!info || !chainStepAllowed(*info, ContextKind::Text)) return {false, {}, "automation.error.step_unknown", tr("action." + step.action)};
        auto done = registry.run(step.action, current, step.params);
        if (done.cancelled) return done;
        if (!done.ok) {
            done.errorDetail = std::to_string(index + 1) + ". " + tr("action." + step.action) + (done.errorDetail.empty() ? "" : ": " + done.errorDetail);
            done.text.clear();
            return done;
        }
        current.text = std::move(done.text);
    }
    return {true, std::move(current.text), {}, {}};
}

}
