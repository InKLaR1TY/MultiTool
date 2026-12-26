#include "items.h"

#include "convert/convert.h"
#include "convert/formats.h"
#include "graph/graph.h"
#include "shared/i18n.h"
#include "shared/ipc.h"
#include "shared/modules.h"
#include "text/text.h"

#include <map>
#include <memory>

namespace mt::automation {
namespace {

struct Steps {
    ActionRegistry registry;
    Json targets;
};

std::string_view mediaName(convert::Media media) {
    using enum convert::Media;
    switch (media) {
    case Image: return "image";
    case Video: return "video";
    case Audio: return "audio";
    case Document: return "document";
    case Table: return "table";
    case Data: return "data";
    case Subtitle: return "subtitle";
    case Model: return "model";
    case Font: return "font";
    case Archive: return "archive";
    default: return "picture";
    }
}

Json targetList(const ConversionGraph& graph) {
    std::map<std::string, Json::Array> sources;
    for (const auto& from : graph.formats())
        for (const auto& target : graph.targets({from}, EngineSet{})) sources[target.format].emplace_back(from);
    Json::Array list;
    for (auto& [id, from] : sources) {
        const auto* format = convert::findFormat(id);
        list.push_back(Json::Object{{"id", id}, {"media", format ? mediaName(format->media) : "data"}, {"from", std::move(from)}});
    }
    return list;
}

const Steps& steps() {
    static const auto made = [] {
        auto result = std::make_unique<Steps>();
        ConversionGraph graph;
        registerTextActions(result->registry);
        registerConvert(result->registry, graph);
        result->targets = targetList(graph);
        return result;
    }();
    return *made;
}

Json strings(const std::vector<std::string>& items) {
    Json::Array list;
    for (const auto& item : items) list.emplace_back(item);
    return list;
}

Json number(const std::optional<double>& value) { return value ? Json(*value) : Json(); }

}

Json describe(const ActionInfo& info) {
    Json::Array params;
    for (const auto& param : info.params) {
        if (param.secret) continue;
        params.push_back(Json::Object{{"id", param.id}, {"type", param.type}, {"choices", param.choices}, {"value", param.defaultValue},
            {"min", number(param.min)}, {"max", number(param.max)}, {"unit", param.unit}, {"required", param.required || info.id == "file.convert"}});
    }
    const auto hint = "tool.hint." + info.id;
    const auto shown = tr(hint);
    return Json::Object{{"id", info.id}, {"title", isUserAction(info.id) ? info.keywords.front() : tr("action." + info.id)}, {"group", info.id.substr(0, info.id.find('.'))}, {"accepts", info.accepts == ContextKind::Text ? "text" : info.accepts == ContextKind::Files ? "files" : "none"},
        {"together", info.batch == "all"}, {"fileTypes", strings(info.fileTypes)}, {"hint", shown == hint ? "" : shown}, {"params", std::move(params)}};
}

Json targetFormats() { return steps().targets; }

namespace {

Json actionList() {
    Json::Array list;
    for (const auto accepts : {ContextKind::Files, ContextKind::Text})
        for (const auto* info : steps().registry.all())
            if (chainStepAllowed(*info, accepts) && moduleInstalled(info->id)) {
                auto action = describe(*info);
                action["accepts"] = accepts == ContextKind::Text ? "text" : "files";
                list.push_back(std::move(action));
            }
    return list;
}

void checkChain(const Json& item) {
    const auto chain = single("chains", item).chains.front();
    if (const auto problem = chainProblem(chain, steps().registry)) throw web::ToolError(problem->key, std::to_string(problem->step) + ": " + problem->detail);
}

}

Json itemsOf(std::string_view list) {
    const auto document = loadAutomationDocument();
    if (!document.value && !document.missing) throw web::ToolError("automation.error.document", document.error);
    return document.value && (*document.value)[list].isArray() ? (*document.value)[list] : Json(Json::Array{});
}

void addChains(web::Module& module) {
    addItemOperations(module, {"auto.chains", "chains", checkChain});
    module.operations["auto.chains.list"] = [](const Json&, web::Call&) -> Json { return Json::Object{{"items", itemsOf("chains")}}; };
    module.operations["auto.chains.actions"] = [](const Json&, web::Call&) -> Json {
        return Json::Object{{"actions", actionList()}, {"targets", steps().targets}};
    };
    module.operations["auto.chains.check"] = [](const Json& input, web::Call&) -> Json {
        const auto chain = single("chains", input["item"]).chains.front();
        const auto problem = chainProblem(chain, steps().registry);
        Json::Array types;
        std::string type;
        for (const auto& step : chain.steps) {
            type = outputType(step.action, step.params, type);
            types.emplace_back(type);
        }
        return Json::Object{{"step", problem ? problem->step : 0}, {"key", problem ? problem->key : ""}, {"text", problem ? tr(problem->key) : ""},
            {"detail", problem ? problem->detail : ""}, {"types", std::move(types)}};
    };
    module.operations["auto.chains.try"] = [](const Json& input, web::Call& call) -> Json {
        checkChain(input["item"]);
        const auto chain = single("chains", input["item"]).chains.front();
        const auto context = sampleContext(input, chain.accepts, call);
        if (chain.accepts == ContextKind::Text) {
            auto done = runTextChain(chain, steps().registry, context);
            if (!done.ok) fail(done);
            return Json::Object{{"text", std::move(done.text)}};
        }
        if (context.files.empty()) throw web::ToolError("tools.error.input");
        const auto reply = pipeRequest("run_action", Json::Object{{"action", chain.id}, {"files", input["files"]}, {"params", Json::Object{}}});
        if (!reply.ok) throw web::ToolError("automation.error.core", reply.error);
        return Json::Object{{"started", true}};
    };
}

void addCommands(web::Module& module) {
    const auto check = [](const Json& item) { single("commands", item); };
    addItemOperations(module, {"auto.commands", "commands", check});
    module.operations["auto.commands.list"] = [](const Json&, web::Call&) -> Json { return Json::Object{{"items", itemsOf("commands")}}; };
    module.operations["auto.commands.check"] = [check](const Json& input, web::Call&) -> Json {
        check(input["item"]);
        return {};
    };
}

}
