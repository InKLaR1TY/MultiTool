#include "menu.h"
#include "paths.h"
#include "strings.h"

#include <algorithm>
#include <filesystem>
#include <stdexcept>

namespace mt {
namespace {

constexpr std::wstring_view menusName = L"menus.json";
constexpr std::int64_t menusVersion = 5;

struct AddedNode {
    std::int64_t version;
    std::string_view id;
};

constexpr AddedNode added[] = {
    {2, "menu.screen"}, {2, "clip.history"}, {2, "image.crop"}, {2, "image.watermark"}, {2, "image.join"},
    {2, "video.rotate"}, {2, "video.join"}, {2, "video.subtitles"},
    {3, "menu.file_tools"}, {3, "menu.system"}, {3, "menu.dev"}, {3, "menu.helpers"}, {3, "text.snippets"},
    {3, "menu.dev_text"}, {3, "help.qr"}, {3, "text.snippet_add"},
    {4, "file.lockers"},
    {5, "menu.auto"}, {5, "menu.user"}, {5, "media.download"}, {5, "media.transcribe"}, {5, "image.background"},
};

MenuNode nodeFrom(const Json& data, std::string_view fallbackId) {
    MenuNode node;
    node.id = data["id"].asString();
    if (node.id.empty()) node.id = fallbackId;
    node.titleKey = data["titleKey"].asString();
    if (node.titleKey.empty()) node.titleKey = "menu." + node.id;
    node.icon = data["icon"].asString();
    node.action = data["action"].asString();
    node.dynamic = data["dynamic"].asString();
    node.params = data["params"];
    const auto& children = data.isArray() ? data.asArray() : data["children"].asArray();
    for (const auto& child : children) {
        if (child.isObject() && !child["id"].asString().empty()) node.children.push_back(nodeFrom(child, {}));
    }
    return node;
}

Json* findNode(Json& node, std::string_view id) {
    if (node["id"].asString() == id) return &node;
    if (auto* children = node.find("children"); children && children->isArray())
        for (auto& child : children->asArray()) if (child.isObject()) if (auto* found = findNode(child, id)) return found;
    return nullptr;
}

void addNewNodes(Json& root, const Json& fresh, std::int64_t version) {
    for (const auto& child : fresh["children"].asArray()) {
        const auto& id = child["id"].asString();
        const auto entry = std::ranges::find(added, id, &AddedNode::id);
        if (entry == std::end(added) || entry->version <= version || findNode(root, id)) {
            addNewNodes(root, child, version);
            continue;
        }
        auto* parent = findNode(root, fresh["id"].asString());
        if (!parent) continue;
        if (!(*parent)["children"].isArray()) (*parent)["children"] = Json::Array{};
        (*parent)["children"].asArray().push_back(child);
    }
}

void addNewItems(Json& menus) {
    const auto version = menus["version"].asInt();
    if (version >= menusVersion) return;
    const auto fresh = defaultMenus();
    for (const auto* name : {"none", "text", "files", "tray"})
        if (auto* root = menus.find(name); root && root->isObject()) addNewNodes(*root, fresh[name], version);
    menus["version"] = menusVersion;
}

}

MenuNode loadMenu(const Json& menus, ContextKind kind, const std::wstring& processName) {
    switch (kind) {
    case ContextKind::Text: return loadMenu(menus, "text", processName);
    case ContextKind::Files: return loadMenu(menus, "files", processName);
    case ContextKind::None: return loadMenu(menus, "none", processName);
    }
    return loadMenu(menus, "none", processName);
}

MenuNode loadMenu(const Json& menus, std::string_view menuId, std::wstring_view processName) {
    if (!processName.empty()) {
        const auto name = std::filesystem::path(processName).filename().native();
        for (const auto& [process, values] : menus["overrides"].asObject()) {
            const auto wide = utf8ToWide(process);
            if (wide && equalsIgnoreCase(*wide, name)) {
                const auto replacement = values.find(menuId);
                if (replacement && (replacement->isObject() || replacement->isArray())) {
                    return nodeFrom(*replacement, menuId);
                }
            }
        }
    }
    return nodeFrom(menus[menuId], menuId);
}

Json defaultMenus() {
    std::string error;
    const auto bytes = readFile(assetsDir() / L"defaults" / menusName, &error);
    if (!bytes) throw std::runtime_error(error);
    auto menus = parseJson(*bytes, &error);
    if (!menus || !menus->isObject()) throw std::runtime_error(error.empty() ? "json.expected_object" : error);
    return std::move(*menus);
}

MenuFile loadMenuFile(const JsonCheck& usable) {
    auto document = loadDocument(menusName, usable);
    MenuFile result;
    result.revision = std::move(document.revision);
    if (document.missing) {
        result.root = defaultMenus();
        result.source = MenuSource::Defaults;
    } else if (document.value) {
        result.root = std::move(*document.value);
        addNewItems(result.root);
        result.source = document.recovered ? MenuSource::Backup : MenuSource::File;
        result.detail = std::move(document.error);
    } else {
        result.root = defaultMenus();
        result.source = MenuSource::DefaultsAfterDamage;
        result.detail = std::move(document.error);
    }
    return result;
}

MenuUpdate updateMenuFile(const JsonChange& change, const JsonCheck& usable, std::string_view expectedRevision,
    std::string* error, std::string* revision) {
    if (error) error->clear();
    try {
        const DocumentLock lock(menusName);
        auto current = loadMenuFile(usable);
        if (!expectedRevision.empty() && current.revision != expectedRevision) return MenuUpdate::Conflict;
        change(current.root);
        current.root["version"] = menusVersion;
        if (!lock.write(current.root, error, usable)) return MenuUpdate::Failed;
        if (revision) *revision = documentRevision(menusName);
        return MenuUpdate::Saved;
    } catch (const std::exception& failure) {
        if (error) *error = failure.what();
        return MenuUpdate::Failed;
    }
}

}
