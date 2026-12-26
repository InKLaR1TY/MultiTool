#include "common.h"

#include "shared/strings.h"

#include <algorithm>
#include <map>

namespace mt::files {
namespace {

bool leftover(const Entry& entry) {
    return entry.size < 1024 * 1024 && (equalsIgnoreCase(entry.name, L"desktop.ini") || equalsIgnoreCase(entry.name, L"Thumbs.db") || equalsIgnoreCase(entry.name, L".DS_Store"));
}

bool serviceName(std::wstring_view name) {
    return std::ranges::any_of(std::initializer_list<std::wstring_view>{L".git", L".hg", L".svn", L".bzr"}, [&](auto service) { return equalsIgnoreCase(name, service); });
}

bool repository(const std::vector<Entry>& entries) {
    const auto has = [&](std::wstring_view name, bool folder) { return std::ranges::any_of(entries, [&](const auto& entry) { return entry.folder() == folder && equalsIgnoreCase(entry.name, name); }); };
    return has(L"HEAD", false) && has(L"refs", true) && has(L"objects", true);
}

bool insideRepository(std::wstring path) {
    for (; path.size() > 3; path = folderOf(path)) {
        std::vector<Entry> entries;
        if (serviceName(nameOf(path)) || (listFolder(path, entries) == ERROR_SUCCESS && repository(entries))) return true;
        if (folderOf(path) == path || folderOf(path).empty()) break;
    }
    return false;
}

bool knownFolder(const std::wstring& path, const std::wstring& real) {
    return std::ranges::any_of(knownFolders(), [&](const auto& known) { return equalsIgnoreCase(known, path) || equalsIgnoreCase(known, real); });
}

const char* untouchable(const Entry& entry, const std::wstring& path, const std::wstring& real, const std::wstring& root, const std::wstring& realRoot) {
    if (entry.link()) return "link";
    if (entry.cloud()) return "cloud";
    if (serviceName(entry.name)) return "repository";
    if (systemText(path, Care::Change) || systemText(real, Care::Change) || (entry.attributes & FILE_ATTRIBUTE_SYSTEM)) return "system";
    if (entry.hidden()) return "hidden";
    if (foreignData(path, root) || foreignData(real, realRoot)) return "programs";
    return nullptr;
}

struct State {
    bool empty = false;
    std::size_t nested = 0;
    std::int64_t modified = 0;
};

struct Search {
    bool leftovers;
    Skipped& skipped;
    const web::Call& call;
    Meter& meter;
    std::wstring root{}, realRoot{};
    std::vector<std::pair<std::wstring, State>> found{};

    std::wstring realOf(const std::wstring& path) const { return path.size() <= root.size() ? realRoot : joined(realRoot, path.substr(joined(root, L"").size())); }

    State look(const std::wstring& path, std::int64_t modified, bool top, int depth) {
        web::stopIfAsked(call);
        meter.at(path);
        meter.add(1);
        std::vector<Entry> entries;
        if (depth > 500 || listFolder(path, entries)) {
            skipped.add(path, "unreadable");
            return {};
        }
        if (repository(entries)) {
            skipped.add(path, "repository");
            return {};
        }
        State state{true, 0, modified};
        std::vector<std::pair<std::wstring, State>> inner;
        for (const auto& entry : entries) {
            if (!entry.folder()) {
                if (!leftovers || !leftover(entry)) state.empty = false;
                continue;
            }
            const auto child = joined(path, entry.name);
            if (const auto* reason = untouchable(entry, child, realOf(child), root, realRoot)) {
                skipped.add(child, reason);
                state.empty = false;
                continue;
            }
            const auto below = look(child, entry.modified, false, depth + 1);
            if (below.empty) {
                state.nested += below.nested + 1;
                inner.emplace_back(child, below);
            } else state.empty = false;
        }
        if (state.empty && knownFolder(path, realOf(path))) state.empty = false;
        if (!state.empty || top) for (auto& item : inner) found.push_back(std::move(item));
        return state;
    }
};

Json find(const Json& input, web::Call& call) {
    Skipped skipped;
    Meter meter(call, 0);
    Search search{input["leftovers"].asBool(), skipped, call, meter};
    for (const auto& root : walkRoots(pathsFrom(input["folders"]), Care::Change, skipped)) {
        if (insideRepository(root)) {
            skipped.add(root, "repository");
            continue;
        }
        search.root = root, search.realRoot = realPath(root);
        search.look(root, 0, true, 0);
    }
    Json::Array items;
    for (const auto& [path, state] : search.found) items.push_back(Json::Object{{"path", narrow(path)}, {"nested", state.nested}, {"modified", milliseconds(state.modified)}});
    return Json::Object{{"items", std::move(items)}, {"skipped", skipped.json()}};
}

Json recycleEmpty(const Json& input, web::Call& call) {
    Json::Array failed, removed;
    std::vector<std::wstring> good;
    Skipped unused;
    Meter meter(call, 0);
    const auto roots = pathsFrom(input["folders"]);
    for (const auto& item : input["items"].asArray()) {
        const auto path = pathFrom(item);
        const auto entry = describe(path);
        const auto root = std::ranges::find_if(roots, [&](const auto& folder) { return path.size() > folder.size() && inside(path, folder); });
        if (root == roots.end()) {
            failed.push_back(failureOf(path, web::ToolError("files.error.system")));
            continue;
        }
        Search search{input["leftovers"].asBool(), unused, call, meter, *root, realPath(*root)};
        bool refused = path.size() <= 3 || systemPlace(path, Care::Change) || insideRepository(path);
        for (auto place = path; !refused && place.size() > root->size(); place = folderOf(place)) {
            const auto part = describe(place);
            refused = part && untouchable(*part, place, search.realOf(place), search.root, search.realRoot);
        }
        if (refused) failed.push_back(failureOf(path, web::ToolError("files.error.system")));
        else if (!entry) failed.push_back(failureOf(path, ERROR_FILE_NOT_FOUND));
        else if (!entry->folder() || entry->link() || !search.look(path, 0, false, 0).empty) failed.push_back(failureOf(path, web::ToolError("file.empty_folders.error.filled")));
        else good.push_back(path);
    }
    for (auto& item : recycle(good, call)) failed.push_back(std::move(item));
    for (const auto& path : good) if (!exists(path)) removed.emplace_back(narrow(path));
    return Json::Object{{"removed", std::move(removed)}, {"failed", std::move(failed)}};
}

}

void addEmptyFolders(web::Module& module) {
    module.operations["file.empty_folders.find"] = find;
    module.operations["file.empty_folders.recycle"] = recycleEmpty;
}

}
