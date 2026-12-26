#include "cleaning.h"

#include <algorithm>

namespace mt::files {
std::vector<Known> knownFrom(const Json& list) {
    std::vector<Known> files;
    for (const auto& item : list.asArray()) files.push_back({pathFrom(item["path"]), static_cast<std::uint64_t>(item["size"].asInt(-1)), item["modified"].asInt()});
    if (files.size() > maxItems) throw web::ToolError("files.error.many");
    return files;
}

std::optional<std::string> changedSince(const Known& file) {
    const auto entry = describe(file.path);
    if (!entry) return "tools.error.path";
    if (entry->folder() || entry->link() || entry->size != file.size || milliseconds(entry->modified) != file.modified) return "files.error.changed";
    return std::nullopt;
}

Json recycleKnown(const std::vector<Known>& files, web::Call& call) {
    Json::Array failed;
    std::vector<std::wstring> good;
    std::vector<const Known*> sources;
    for (const auto& file : files) {
        if (systemPlace(file.path, Care::Change)) failed.push_back(failureOf(file.path, web::ToolError("files.error.system")));
        else if (const auto problem = changedSince(file)) failed.push_back(failureOf(file.path, web::ToolError(*problem)));
        else {
            good.push_back(file.path);
            sources.push_back(&file);
        }
    }
    for (auto& item : recycle(good, call)) failed.push_back(std::move(item));
    Json::Array removed;
    std::uint64_t bytes = 0;
    for (std::size_t i = 0; i < good.size(); ++i) {
        if (exists(good[i])) continue;
        removed.emplace_back(narrow(good[i]));
        bytes += sources[i]->size;
    }
    return Json::Object{{"removed", std::move(removed)}, {"bytes", bytes}, {"failed", std::move(failed)}};
}

bool sameFile(const std::wstring& left, const std::wstring& right) {
    if (folded(left) == folded(right)) return true;
    const auto a = identity(left), b = identity(right);
    return !a || !b || *a == *b;
}

}
