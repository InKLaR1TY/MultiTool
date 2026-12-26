#pragma once

#include "install.h"

namespace mt::setup {

class Workspace {
public:
    explicit Workspace(const std::filesystem::path& parent = std::filesystem::temp_directory_path());
    ~Workspace();
    Workspace(const Workspace&) = delete;
    Workspace& operator=(const Workspace&) = delete;
    std::filesystem::path path;
};

struct Session {
    std::optional<Package> main, original;
    std::filesystem::path folder, home;
    std::optional<Installed> installed;
    ModuleCatalog catalog;
    ModuleSelection selected;
    bool inside = false, present = false;

    std::vector<const Package*> packages() const;
    FileList files() const;
    bool samePackage() const;
};

Session openSession(const std::filesystem::path& program, const std::filesystem::path& folder, bool alone);
void usePackage(Session& session, Package package);
ModuleSelection lightModules(const ModuleCatalog& catalog);
void prepareAssets(const Session& session, const std::filesystem::path& workspace);

}
