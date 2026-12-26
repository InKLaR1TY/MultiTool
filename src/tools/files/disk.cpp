#include "cleaning.h"

#include <algorithm>
#include <mutex>
#include <unordered_map>

namespace mt::files {
namespace {

struct Node {
    std::wstring name;
    std::int64_t parent = -1;
    std::uint64_t size = 0, allocated = 0, files = 0, folders = 0;
    std::vector<std::uint32_t> children;
};

struct Tree {
    std::wstring root;
    std::vector<Node> nodes;
};

std::mutex guard;
std::shared_ptr<const Tree> current;

std::shared_ptr<const Tree> tree() {
    const std::lock_guard lock(guard);
    if (!current) throw web::ToolError("file.disk.error.scan");
    return current;
}

std::wstring pathOf(const Tree& tree, std::size_t index) {
    if (tree.nodes[index].parent < 0) return tree.root;
    return joined(pathOf(tree, static_cast<std::size_t>(tree.nodes[index].parent)), tree.nodes[index].name);
}

Json show(const Tree& tree, std::int64_t index) {
    if (index < 0 || index >= static_cast<std::int64_t>(tree.nodes.size())) throw web::ToolError("tools.error.input");
    const auto& node = tree.nodes[static_cast<std::size_t>(index)];
    const auto path = pathOf(tree, static_cast<std::size_t>(index));
    Json::Array items;
    for (const auto child : node.children) {
        const auto& folder = tree.nodes[child];
        items.push_back(Json::Object{{"id", child}, {"path", narrow(joined(path, folder.name))}, {"directory", true}, {"size", folder.size}, {"allocated", folder.allocated},
            {"files", folder.files}, {"folders", folder.folders}});
    }
    std::vector<Entry> entries;
    std::uint64_t otherSize = 0, otherAllocated = 0, others = 0;
    listFolder(path, entries);
    std::erase_if(entries, [](const Entry& entry) { return entry.folder(); });
    std::ranges::sort(entries, std::greater{}, &Entry::size);
    for (std::size_t i = 0; i < entries.size(); ++i) {
        if (i < 500) items.push_back(Json::Object{{"id", -1}, {"path", narrow(joined(path, entries[i].name))}, {"directory", false}, {"size", entries[i].size},
            {"allocated", entries[i].allocated}, {"files", 1}, {"folders", 0}, {"modified", milliseconds(entries[i].modified)}, {"cloud", entries[i].cloud()}});
        else otherSize += entries[i].size, otherAllocated += entries[i].allocated, ++others;
    }
    Json::Array trail;
    for (auto at = index; at >= 0; at = tree.nodes[static_cast<std::size_t>(at)].parent)
        trail.insert(trail.begin(), Json::Object{{"id", at}, {"name", at ? narrow(tree.nodes[static_cast<std::size_t>(at)].name) : narrow(tree.root)}});
    return Json::Object{{"id", index}, {"path", narrow(path)}, {"trail", std::move(trail)}, {"size", node.size}, {"allocated", node.allocated}, {"files", node.files}, {"folders", node.folders},
        {"others", Json::Object{{"count", others}, {"size", otherSize}, {"allocated", otherAllocated}}}, {"items", std::move(items)}};
}

Json scan(const Json& input, web::Call& call) {
    Skipped skipped;
    const auto roots = walkRoots({pathFrom(input["folder"])}, Care::Read, skipped);
    if (roots.empty()) {
        const auto reason = skipped.json()["items"].asArray().at(0)["reason"].asString();
        throw web::ToolError(reason == "system" ? "files.error.system" : "file.disk.error.place");
    }
    auto made = std::make_shared<Tree>();
    made->root = roots.front();
    auto& nodes = made->nodes;
    nodes.push_back({});
    std::unordered_map<std::wstring, std::uint32_t> waiting{{roots.front(), 0}};
    Meter meter(call, 0);
    Walk options{.care = Care::Read};
    options.visit = [&](const std::wstring& path, const std::vector<Entry>& entries) {
        const auto found = waiting.find(path);
        const auto index = found->second;
        waiting.erase(found);
        meter.at(path);
        meter.add(entries.size());
        for (const auto& entry : entries) {
            if (entry.folder()) {
                const auto child = static_cast<std::uint32_t>(nodes.size());
                nodes.push_back({entry.name, index});
                nodes[index].children.push_back(child);
                waiting.emplace(joined(path, entry.name), child);
            } else if (!entry.link()) {
                nodes[index].size += entry.size;
                nodes[index].allocated += entry.allocated;
                ++nodes[index].files;
            }
        }
    };
    walk(roots, options, skipped, call);
    for (std::size_t i = nodes.size(); i-- > 1;) {
        auto& parent = nodes[static_cast<std::size_t>(nodes[i].parent)];
        parent.size += nodes[i].size;
        parent.allocated += nodes[i].allocated;
        parent.files += nodes[i].files;
        parent.folders += nodes[i].folders + 1;
    }
    {
        const std::lock_guard lock(guard);
        current = made;
    }
    auto result = show(*made, 0);
    result.asObject().emplace_back("skipped", skipped.json());
    ULARGE_INTEGER free{}, total{};
    if (made->root.size() == 3 && GetDiskFreeSpaceExW(made->root.c_str(), nullptr, &total, &free))
        result.asObject().emplace_back("disk", Json::Object{{"total", total.QuadPart}, {"free", free.QuadPart}});
    return result;
}

Json places(const Json&, web::Call&) {
    Json::Array items;
    wchar_t names[256]{};
    GetLogicalDriveStringsW(255, names);
    for (const wchar_t* name = names; *name; name += wcslen(name) + 1) {
        const auto type = GetDriveTypeW(name);
        ULARGE_INTEGER free{}, total{};
        if ((type != DRIVE_FIXED && type != DRIVE_REMOVABLE) || !GetDiskFreeSpaceExW(name, nullptr, &total, &free)) continue;
        items.push_back(Json::Object{{"path", narrow(name)}, {"total", total.QuadPart}, {"free", free.QuadPart}});
    }
    return Json::Object{{"items", std::move(items)}};
}

}

void addDisk(web::Module& module) {
    module.operations["file.disk.places"] = places;
    module.operations["file.disk.scan"] = scan;
    module.operations["file.disk.open"] = [](const Json& input, web::Call&) { return show(*tree(), input["id"].asInt(-1)); };
}

}
