#pragma once

#include "actions.h"
#include "settings.h"

namespace mt {

struct MenuNode {
    std::string id, titleKey, icon, action, dynamic;
    Json params;
    std::vector<MenuNode> children;
};

MenuNode loadMenu(const Json& menus, ContextKind kind, const std::wstring& processName);
MenuNode loadMenu(const Json& menus, std::string_view menuId, std::wstring_view processName = {});

enum class MenuSource { File, Backup, Defaults, DefaultsAfterDamage };

struct MenuFile {
    Json root;
    std::string revision;
    MenuSource source = MenuSource::File;
    std::string detail;
};

enum class MenuUpdate { Saved, Conflict, Failed };

Json defaultMenus();
MenuFile loadMenuFile(const JsonCheck& usable = {});
MenuUpdate updateMenuFile(const JsonChange& change, const JsonCheck& usable = {},
    std::string_view expectedRevision = {}, std::string* error = nullptr, std::string* revision = nullptr);

}
