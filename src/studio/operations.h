#pragma once

#include "menu.h"
#include "modules.h"
#include "protocol.h"

#include <filesystem>

namespace mt::studio {

struct Outcome {
    Json reply;
    bool notifyCore = false;
    bool outside = false;
};

Json probeEngine(const std::string& configured);

class Operations {
public:
    HWND window = nullptr;
    std::wstring browserVersion;
    Settings settings = Settings::load();
    Json engine = Json::Object{{"found", false}, {"version", ""}, {"path", ""}, {"pending", true}};

    Outcome call(const Request& request);
    std::function<void(Json)> event;
    Json state();
    static Json packs();
    std::optional<Json> outsideChange();
    Outcome previewImport(const std::filesystem::path& file);
    std::string configuredEngine() const;

private:
    Outcome replaceAll(const Json& root, const Json& menus);
    void useLanguage(const std::string& before);
    Outcome changed(Json reply) const;
    Outcome importAll(const Json& payload);
    Outcome saveMenus(const Json& payload);
    Outcome resetMenu(const Json& payload);
    Outcome integrate(bool shell, bool enabled);
    Json openTargetFor(const std::string& target);

    Json chooseHome();

    Modules modules_;
    std::string menusRevision_, ownRevision_;
    std::optional<Bundle> import_;
    int importId_ = 0;
    bool warned_ = false;
};

}
