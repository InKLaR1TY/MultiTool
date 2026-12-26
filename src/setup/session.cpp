#include "session.h"

#include "exchange.h"
#include "programs.h"
#include "shared/i18n.h"
#include "shared/paths.h"

#include <windows.h>
#include <shlobj.h>

namespace mt::setup {
namespace {

std::filesystem::path knownPath(REFKNOWNFOLDERID id) {
    PWSTR value = nullptr;
    std::filesystem::path path;
    if (SUCCEEDED(SHGetKnownFolderPath(id, KF_FLAG_DEFAULT, nullptr, &value))) path = value;
    CoTaskMemFree(value);
    return path;
}

std::filesystem::path usualFolder() {
    std::error_code error;
    for (const auto& folder : {registeredFolder(), autostartFolder()})
        if (!folder.empty() && (std::filesystem::exists(folder / L"mt-core.exe", error) || std::filesystem::exists(folder / L"setup" / L"installed.json", error) ||
            Exchange::unfinished(folder))) return folder;
    return knownPath(FOLDERID_LocalAppData) / L"Programs" / L"MultiTool";
}

}

Workspace::Workspace(const std::filesystem::path& parent) {
    path = parent / (L"MultiTool-setup-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64()));
    std::filesystem::create_directories(path);
}

Workspace::~Workspace() {
    std::error_code ignored;
    std::filesystem::remove_all(path, ignored);
}

std::vector<const Package*> Session::packages() const {
    std::vector<const Package*> result;
    if (main) result.push_back(&*main);
    if (original) result.push_back(&*original);
    return result;
}

FileList Session::files() const {
    FileList result;
    for (const auto* package : packages()) result.insert(package->files().begin(), package->files().end());
    if (installed) for (const auto& [name, file] : installed->files) if (name.starts_with("engines/")) result.emplace(name, file);
    return result;
}

bool Session::samePackage() const { return main && installed && installed->version == main->version(); }

void usePackage(Session& session, Package package) {
    if (session.main && session.main->version() == package.version()) session.original = std::move(package);
    else session.main = std::move(package);
    const auto catalog = packageModules(*session.packages().front());
    if (!catalog) throw Failure{"setup.error.package", "modules.json"};
    session.catalog = *catalog;
}

Session openSession(const std::filesystem::path& program, const std::filesystem::path& folder, bool alone) {
    Session session;
    session.main = Package::open(program);
    const auto parent = program.parent_path();
    session.inside = !session.main && samePath(parent.filename(), L"setup");
    session.folder = !folder.empty() ? folder : session.inside ? parent.parent_path() : usualFolder();
    std::error_code error;
    if (alone && Exchange::unfinished(session.folder) && runningFrom(session.folder).empty()) Exchange::recover(session.folder);
    session.installed = readInstalled(session.folder);
    session.present = std::filesystem::exists(session.folder / L"mt-core.exe", error);
    if (!session.main) {
        session.main = Package::open(session.folder / L"setup" / L"files.zip");
        if (session.installed && !session.installed->source.empty()) {
            auto original = Package::open(session.installed->source);
            if (original && original->version() == session.installed->version) (session.main ? session.original : session.main) = std::move(original);
        }
    }
    if (session.main) {
        const auto catalog = packageModules(*session.main);
        if (!catalog) throw Failure{"setup.error.package", "modules.json"};
        session.catalog = *catalog;
    } else if (const auto catalog = loadModules(session.folder / L"assets")) {
        session.catalog = *catalog;
    }
    session.selected = session.installed && session.installed->modules ? upgradedSelection(session.catalog, *session.installed->modules) : allModules(session.catalog);
    session.home = savedHome().value_or(defaultHome());
    return session;
}

ModuleSelection lightModules(const ModuleCatalog& catalog) {
    ModuleSelection result;
    for (const auto& group : catalog.groups) for (const auto& item : group.items) if (item.engines.empty()) result.insert(item.id);
    return result;
}

void prepareAssets(const Session& session, const std::filesystem::path& workspace) {
    if (session.main) {
        for (const auto& [name, file] : session.main->files()) if (name.starts_with("assets/")) session.main->extract(name, under(workspace, name), {});
    } else {
        std::error_code error;
        std::filesystem::copy(session.folder / L"assets", workspace / L"assets", std::filesystem::copy_options::recursive, error);
        if (error) throw Failure{"setup.error.no_package", {}};
    }
    useAssets(workspace / L"assets");
    setLanguage("en");
    setLanguage("ru");
}

}
