#pragma once

#include "json.h"

#include <filesystem>
#include <set>

namespace mt {

struct ModuleItem {
    std::string id;
    std::vector<std::string> files, engines, optional, actions;
};

struct ModuleGroup {
    std::string id;
    std::vector<std::string> files;
    std::vector<ModuleItem> items;
};

struct ModuleCatalog {
    std::vector<std::string> files, setup;
    std::vector<ModuleGroup> groups;
};

using ModuleSelection = std::set<std::string, std::less<>>;

struct ModuleState {
    ModuleSelection installed, known;
};

std::optional<ModuleCatalog> readModules(const Json& json);
std::optional<ModuleCatalog> loadModules(const std::filesystem::path& assets);
ModuleSelection allModules(const ModuleCatalog& catalog);
ModuleSelection upgradedSelection(const ModuleCatalog& catalog, const ModuleState& state);
Json moduleStateJson(const ModuleCatalog& catalog, const ModuleSelection& installed);
std::optional<ModuleState> readModuleState(const Json& json);

std::filesystem::path moduleStateFile();
bool moduleInstalled(std::string_view action);
void useAbsentModules(ModuleSelection absent);
void reloadModules();

}
