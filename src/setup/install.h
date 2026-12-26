#pragma once

#include "selection.h"

namespace mt::setup {

enum class Stage { Check, Unpack, Download, Stop, Replace, Move, Finish };

struct Step {
    Stage stage = Stage::Check;
    std::uint64_t done = 0, total = 0;
};

struct Plan {
    std::filesystem::path folder, home;
    ModuleSelection selected;
    std::optional<bool> autostart, shellMenu;
    std::string language;
    bool keepFiles = true, portable = false, download = false, start = true;
};

struct Report {
    bool ok = false, cancelled = false;
    std::string errorKey, errorDetail;
    std::vector<std::string> missingEngines;
    std::size_t added = 0, removed = 0;
};

struct Installed {
    std::string version;
    FileList files;
    std::filesystem::path source;
    bool keepFiles = true, portable = false;
    std::optional<ModuleState> modules;
};

using Watch = std::function<void(const Step&)>;

std::optional<Installed> readInstalled(const std::filesystem::path& folder);
std::filesystem::path programFolder(const std::filesystem::path& chosen);
std::string folderProblem(const std::filesystem::path& folder);
std::vector<std::string> absentEngines(const ModuleCatalog& catalog, const ModuleSelection& selected,
    const std::vector<const Package*>& packages, const std::filesystem::path& folder);
std::optional<ModuleCatalog> packageModules(const Package& package);

Report install(const std::vector<const Package*>& packages, const Plan& plan, std::stop_token stop, const Watch& watch = {});
Report uninstall(const std::filesystem::path& folder, bool withHome, const Watch& watch = {});
Report moveHome(const std::filesystem::path& folder, const std::filesystem::path& home, std::stop_token stop, const Watch& watch = {});
Json reportJson(const Report& report);

}
