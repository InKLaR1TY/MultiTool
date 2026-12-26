#include "names.h"

namespace mt::files {
namespace {

std::vector<Change> changesFrom(const Json& input) {
    std::vector<Change> changes;
    for (const auto& item : input["items"].asArray()) {
        const auto from = pathFrom(item["path"]);
        changes.push_back({from, joined(folderOf(from), wide(item["name"].asString()))});
    }
    if (changes.size() > maxItems) throw web::ToolError("files.error.many");
    return changes;
}

Json check(const Json& input, web::Call&) {
    Json::Array problems;
    const auto changes = changesFrom(input);
    const auto found = changeProblems(changes);
    for (std::size_t i = 0; i < found.size(); ++i) if (!found[i].empty()) problems.push_back(Json::Object{{"index", i}, {"problem", found[i]}});
    return Json::Object{{"problems", std::move(problems)}};
}

Json apply(const Json& input, web::Call& call) {
    auto changes = changesFrom(input);
    for (const auto& change : changes) refuseSystemPlace(change.from);
    const auto problems = changeProblems(changes);
    std::vector<Change> good;
    std::vector<std::size_t> places;
    for (std::size_t i = 0; i < changes.size(); ++i) {
        if (!problems[i].empty()) continue;
        good.push_back(changes[i]);
        places.push_back(i);
    }
    Journal journal("file.rename");
    auto outcome = renameAll(good, journal, call);
    Json::Array paths;
    for (const auto& change : changes) paths.emplace_back(narrow(change.from));
    for (std::size_t i = 0; i < good.size(); ++i) paths[places[i]] = outcome.paths[i];
    const auto undo = journal.finish(outcome.done);
    return Json::Object{{"done", outcome.done}, {"failed", std::move(outcome.failed)}, {"cancelled", outcome.cancelled}, {"paths", std::move(paths)}, {"undo", undo}};
}

}

void addRename(web::Module& module) {
    module.operations["file.rename.list"] = listItems;
    module.operations["file.rename.check"] = check;
    module.operations["file.rename.apply"] = apply;
    addUndo(module, "file.rename");
}

}
