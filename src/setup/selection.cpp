#include "selection.h"

#include <algorithm>
#include <ranges>

namespace mt::setup {
namespace {

bool covers(std::string_view entry, std::string_view name) {
    return name.starts_with(entry) && (name.size() == entry.size() || name[entry.size()] == '/');
}

bool listed(const std::vector<std::string>& entries, std::string_view name) {
    return std::ranges::any_of(entries, [&](const auto& entry) { return covers(entry, name); });
}

}

ModuleSelection neededEngines(const ModuleCatalog& catalog, const ModuleSelection& selected) {
    ModuleSelection engines;
    for (const auto& group : catalog.groups)
        for (const auto& item : group.items) if (selected.contains(item.id)) engines.insert(item.engines.begin(), item.engines.end());
    return engines;
}

bool fileNeeded(const ModuleCatalog& catalog, const ModuleSelection& selected, std::string_view name) {
    if (listed(catalog.files, name) || covers("setup", name)) return true;
    for (const auto& group : catalog.groups) {
        const bool shared = listed(group.files, name);
        for (const auto& item : group.items) {
            if (!selected.contains(item.id)) continue;
            if (shared || listed(item.files, name)) return true;
            for (const auto& engine : item.engines) if (covers("engines/" + engine, name)) return true;
        }
    }
    return false;
}

std::uint64_t selectionSize(const ModuleCatalog& catalog, const ModuleSelection& selected, const FileList& files) {
    std::uint64_t total = 0;
    for (const auto& [name, file] : files) if (fileNeeded(catalog, selected, name)) total += file.size;
    return total;
}

std::uint64_t moduleSize(const ModuleCatalog&, const ModuleItem& item, const FileList& files) {
    std::uint64_t total = 0;
    for (const auto& [name, file] : files) {
        const bool engine = std::ranges::any_of(item.engines, [&](const auto& id) { return covers("engines/" + id, name); });
        if (engine || listed(item.files, name)) total += file.size;
    }
    return total;
}

std::optional<ModuleSelection> parseSelection(const ModuleCatalog& catalog, std::string_view names) {
    ModuleSelection result;
    for (const auto part : names | std::views::split(',')) {
        const std::string_view name(part.begin(), part.end());
        if (name.empty()) continue;
        bool found = false;
        for (const auto& group : catalog.groups) {
            for (const auto& item : group.items) {
                if (group.id != name && item.id != name) continue;
                result.insert(item.id);
                found = true;
            }
        }
        if (!found) return std::nullopt;
    }
    return result;
}

}
