#include "catalog.h"
#include "convert/convert.h"
#include "engines/engines.h"
#include "screen/actions.h"
#include "shared/paths.h"
#include "text/text.h"
#include "tools/catalog/tools.h"

namespace mt {
namespace {

Json textList(const std::vector<std::string>& items) {
    Json::Array list;
    for (const auto& item : items) list.emplace_back(item);
    return list;
}

Json optionalNumber(const std::optional<double>& value) {
    return value ? Json(*value) : Json();
}

std::string_view contextName(ContextKind kind) {
    switch (kind) {
    case ContextKind::Text: return "text";
    case ContextKind::Files: return "files";
    default: return "none";
    }
}

Json paramJson(const ActionParam& param) {
    return Json::Object{
        {"id", param.id},
        {"type", param.type},
        {"default", param.secret ? Json() : param.defaultValue},
        {"choices", param.choices},
        {"min", optionalNumber(param.min)},
        {"max", optionalNumber(param.max)},
        {"step", optionalNumber(param.step)},
        {"unit", param.unit},
        {"required", param.required},
        {"secret", param.secret},
        {"visibleWhen", param.visibleWhen},
    };
}

Json actionJson(const ActionInfo& info) {
    Json::Array params;
    for (const auto& param : info.params) params.push_back(paramJson(param));
    return Json::Object{
        {"id", info.id},
        {"group", actionGroup(info)},
        {"keywords", textList(info.keywords)},
        {"accepts", contextName(info.accepts)},
        {"fileTypes", textList(info.fileTypes)},
        {"minItems", info.minItems},
        {"host", info.host},
        {"result", info.result},
        {"icon", info.icon},
        {"engines", textList(info.engines)},
        {"ui", info.ui},
        {"batch", info.batch},
        {"params", std::move(params)},
    };
}

Json edgeJson(const Edge& edge) {
    return Json::Object{
        {"from", edge.from},
        {"to", edge.to},
        {"quality", edge.quality},
        {"cost", edge.cost},
        {"engines", textList(edge.engines)},
        {"multipleOutputs", edge.multipleOutputs},
        {"notices", textList(edge.notices)},
    };
}

Json engineJson(const EngineInfo& info) {
    return Json::Object{
        {"id", info.id},
        {"name", info.name},
        {"kind", info.kind},
        {"version", info.version},
        {"license", info.license},
        {"sizeBytes", info.sizeBytes ? Json(*info.sizeBytes) : Json()},
        {"downloadable", !info.url.empty() && !info.sha256.empty()},
    };
}

}

void registerAll(ActionRegistry& registry, ConversionGraph& graph) {
    registerTextActions(registry);
    registerScreenActions(registry);
    registerToolWindows(registry);
    registerConvert(registry, graph);
}

Json catalogJson(const ActionRegistry& registry, const ConversionGraph& graph) {
    Json::Array actions;
    for (const auto* info : registry.all()) actions.push_back(actionJson(*info));
    Json::Array edges;
    for (const auto& edge : graph.edges()) edges.push_back(edgeJson(edge));
    Json::Array engines;
    for (const auto& info : engineRegistry()) engines.push_back(engineJson(info));
    return Json::Object{
        {"version", 1},
        {"actions", std::move(actions)},
        {"edges", std::move(edges)},
        {"engines", std::move(engines)},
    };
}

std::string catalogText() {
    ActionRegistry registry;
    ConversionGraph graph;
    registerAll(registry, graph);
    return dumpJson(catalogJson(registry, graph), 1);
}

bool writeCatalog(const std::filesystem::path& file, std::string* error) {
    if (!file.is_absolute() || !file.has_filename()) {
        if (error) *error = "catalog.path";
        return false;
    }
    return writeFileAtomic(file, catalogText(), error);
}

}
