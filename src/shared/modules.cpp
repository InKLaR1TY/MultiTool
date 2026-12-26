#include "modules.h"

#include "paths.h"

#include <algorithm>
#include <mutex>

namespace mt {
namespace {

std::mutex guard;
std::optional<ModuleSelection> absentActions;

std::vector<std::string> strings(const Json& list) {
    std::vector<std::string> result;
    for (const auto& item : list.asArray()) if (!item.asString().empty()) result.push_back(item.asString());
    return result;
}

ModuleSelection selection(const Json& list) {
    const auto items = strings(list);
    return {items.begin(), items.end()};
}

ModuleSelection savedAbsent() {
    const auto bytes = readFile(moduleStateFile());
    const auto state = bytes ? parseJson(*bytes) : std::nullopt;
    return state ? selection((*state)["absent"]) : ModuleSelection{};
}

}

std::optional<ModuleCatalog> readModules(const Json& json) {
    ModuleCatalog catalog;
    catalog.files = strings(json["files"]);
    catalog.setup = strings(json["setup"]);
    ModuleSelection seen;
    for (const auto& data : json["groups"].asArray()) {
        ModuleGroup group{data["id"].asString(), strings(data["files"]), {}};
        for (const auto& entry : data["items"].asArray()) {
            ModuleItem item;
            item.id = entry.isString() ? entry.asString() : entry["id"].asString();
            item.files = strings(entry["files"]);
            item.engines = strings(entry["engines"]);
            item.optional = strings(entry["optional"]);
            item.actions = strings(entry["actions"]);
            if (item.actions.empty()) item.actions = {item.id};
            if (item.id.empty() || !seen.insert(item.id).second) return std::nullopt;
            group.items.push_back(std::move(item));
        }
        if (group.id.empty() || group.items.empty()) return std::nullopt;
        catalog.groups.push_back(std::move(group));
    }
    return catalog.groups.empty() ? std::nullopt : std::optional(std::move(catalog));
}

std::optional<ModuleCatalog> loadModules(const std::filesystem::path& assets) {
    const auto bytes = readFile(assets / L"modules.json");
    const auto json = bytes ? parseJson(*bytes) : std::nullopt;
    return json ? readModules(*json) : std::nullopt;
}

ModuleSelection allModules(const ModuleCatalog& catalog) {
    ModuleSelection all;
    for (const auto& group : catalog.groups) for (const auto& item : group.items) all.insert(item.id);
    return all;
}

ModuleSelection upgradedSelection(const ModuleCatalog& catalog, const ModuleState& state) {
    ModuleSelection result;
    for (const auto& group : catalog.groups) {
        const bool complete = std::ranges::all_of(group.items, [&](const ModuleItem& item) {
            return !state.known.contains(item.id) || state.installed.contains(item.id);
        });
        const bool familiar = std::ranges::any_of(group.items, [&](const ModuleItem& item) { return state.known.contains(item.id); });
        const bool everything = std::ranges::includes(state.installed, state.known);
        for (const auto& item : group.items)
            if (state.installed.contains(item.id) || (!state.known.contains(item.id) && (familiar ? complete : everything))) result.insert(item.id);
    }
    return result;
}

Json moduleStateJson(const ModuleCatalog& catalog, const ModuleSelection& installed) {
    Json::Array present, known, absent;
    ModuleSelection usable;
    for (const auto& group : catalog.groups)
        for (const auto& item : group.items) if (installed.contains(item.id)) usable.insert(item.actions.begin(), item.actions.end());
    ModuleSelection listed;
    for (const auto& group : catalog.groups) {
        for (const auto& item : group.items) {
            known.emplace_back(item.id);
            if (installed.contains(item.id)) present.emplace_back(item.id);
            for (const auto& action : item.actions)
                if (!usable.contains(action) && listed.insert(action).second) absent.emplace_back(action);
        }
    }
    return Json::Object{{"version", 1}, {"installed", std::move(present)}, {"known", std::move(known)}, {"absent", std::move(absent)}};
}

std::optional<ModuleState> readModuleState(const Json& json) {
    if (!json["installed"].isArray() || !json["known"].isArray()) return std::nullopt;
    return ModuleState{selection(json["installed"]), selection(json["known"])};
}

std::filesystem::path moduleStateFile() { return executableDir() / L"modules.json"; }

bool moduleInstalled(std::string_view action) {
    const std::lock_guard lock(guard);
    if (!absentActions) absentActions = savedAbsent();
    return !absentActions->contains(action);
}

void useAbsentModules(ModuleSelection absent) {
    const std::lock_guard lock(guard);
    absentActions = std::move(absent);
}

void reloadModules() { useAbsentModules(savedAbsent()); }

}
