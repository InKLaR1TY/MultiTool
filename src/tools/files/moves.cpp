#include "cleaning.h"
#include "names.h"

#include <map>
#include <set>

namespace mt::files {
namespace {

constexpr std::size_t longest = 255;

std::wstring numberedName(std::wstring stem, const std::wstring& extension, int number) {
    const auto tail = number == 1 ? extension : L" (" + std::to_wstring(number) + L")" + extension;
    if (tail.size() >= longest) throw web::ToolError("files.error.name");
    if (stem.size() + tail.size() > longest) stem.resize(longest - tail.size());
    if (!stem.empty() && IS_HIGH_SURROGATE(stem.back())) stem.pop_back();
    return stem + tail;
}

std::wstring freeName(const std::wstring& folder, const std::wstring& name, std::set<std::wstring>& taken, const web::Call& call) {
    const auto dot = name.rfind(L'.');
    const auto stem = dot == name.npos || !dot ? name : name.substr(0, dot), extension = dot == name.npos || !dot ? std::wstring() : name.substr(dot);
    for (int number = 1; number < 10000; ++number) {
        web::stopIfAsked(call);
        auto path = joined(folder, numberedName(stem, extension, number));
        if (taken.contains(folded(path))) continue;
        const auto code = presence(path);
        if (code != ERROR_SUCCESS && code != ERROR_FILE_NOT_FOUND) fail(code, path);
        if (code == ERROR_FILE_NOT_FOUND && taken.insert(folded(path)).second) return path;
    }
    throw web::ToolError("files.error.exists");
}

bool goodFolder(const std::wstring& folder) {
    if (folder.size() <= 3) return true;
    const auto name = nameOf(folder);
    return folder.starts_with(L"\\\\") || (nameProblem(name).empty() && goodFolder(folderOf(folder)));
}

std::string folderProblem(const std::wstring& folder) {
    if (!goodFolder(folder)) return "name";
    if (systemPlace(folder, Care::Change)) return "system";
    const auto code = folder[1] == L':' && GetDriveTypeW(folder.substr(0, 3).c_str()) == DRIVE_NO_ROOT_DIR ? ERROR_PATH_NOT_FOUND : presence(folder);
    return code == ERROR_SUCCESS || code == ERROR_FILE_NOT_FOUND ? "" : "unavailable";
}

Json plan(const Json& input, web::Call& call) {
    Json::Array items;
    std::set<std::wstring> taken;
    std::map<std::wstring, std::string> folders;
    if (input["items"].asArray().size() > maxItems) throw web::ToolError("files.error.many");
    for (const auto& item : input["items"].asArray()) {
        web::stopIfAsked(call);
        const auto path = pathFrom(item["path"]);
        std::string problem;
        std::wstring to;
        if (item["action"].asString() != "recycle") {
            const auto folder = pathFrom(item["folder"]);
            const auto [place, fresh] = folders.try_emplace(folded(folder));
            if (fresh) place->second = folderProblem(folder);
            if (problem = place->second; !problem.empty()) web::stopIfAsked(call);
            else if (folded(folder) == folded(folderOf(path))) problem = "same";
            else if (item["action"].asString() == "copy" && exists(joined(folder, nameOf(path)))) problem = "exists";
            else try {
                to = freeName(folder, nameOf(path), taken, call);
            } catch (const web::ToolError& error) {
                if (error.key == "tools.error.cancelled") throw;
                problem = error.key == "files.error.exists" ? "exists" : error.key == "files.error.name" ? "name" : "unavailable";
            }
        }
        if (systemPlace(path, Care::Change)) problem = "system";
        Json::Object found{{"to", narrow(to)}, {"problem", problem}};
        if (item["action"].asString() == "recycle") if (const auto entry = describe(path)) {
            found.emplace_back("size", entry->size);
            found.emplace_back("modified", milliseconds(entry->modified));
        }
        items.push_back(std::move(found));
    }
    return Json::Object{{"items", std::move(items)}};
}

Json apply(const std::string& tool, const Json& input, web::Call& call) {
    const auto& items = input["items"].asArray();
    Journal journal(tool);
    Json::Array failed;
    std::vector<Known> removed;
    std::size_t moved = 0, copied = 0;
    bool cancelled = false;
    Meter meter(call, items.size());
    for (const auto& item : items) {
        if (call.stop.stop_requested()) {
            cancelled = true;
            break;
        }
        const auto path = pathFrom(item["path"]);
        const auto& action = item["action"].asString();
        meter.at(path);
        meter.add(1);
        try {
            refuseSystemPlace(path);
            const auto entry = describe(path);
            if (!entry) fail(ERROR_FILE_NOT_FOUND, path);
            if (entry->folder() || entry->link()) throw web::ToolError("files.error.not_file");
            if (action == "recycle") {
                removed.push_back({path, static_cast<std::uint64_t>(item["size"].asInt(-1)), item["modified"].asInt()});
                continue;
            }
            const auto to = pathFrom(item["to"]);
            if (systemPlace(to, Care::Change)) throw web::ToolError("files.error.system");
            if (!nameProblem(nameOf(to)).empty() || !goodFolder(folderOf(to))) throw web::ToolError("files.error.name");
            makeFolders(folderOf(to), journal);
            if (action == "copy") {
                transfer(path, to, call, false);
                const auto made = describe(to);
                journal.step(Json::Object{{"copied", narrow(to)}, {"size", made ? made->size : 0}, {"modified", made ? made->modified : 0}});
                ++copied;
            } else if (const auto code = moveItem(path, to, journal, &call)) fail(code, path);
            else ++moved;
        } catch (const web::ToolError& error) {
            if (error.key == "files.error.journal") throw;
            if (error.key == "tools.error.cancelled") {
                cancelled = true;
                break;
            }
            failed.push_back(failureOf(path, error));
        }
    }
    const auto undo = journal.finish(moved + copied);
    std::size_t recycled = 0;
    if (!cancelled && !removed.empty()) {
        auto result = recycleKnown(removed, call);
        recycled = result["removed"].asArray().size();
        for (auto& item : result["failed"].asArray()) failed.push_back(std::move(item));
    }
    return Json::Object{{"moved", moved}, {"copied", copied}, {"recycled", recycled}, {"failed", std::move(failed)}, {"cancelled", cancelled}, {"undo", undo}};
}

void add(web::Module& module, const std::string& tool) {
    module.operations[tool + ".list"] = listItems;
    module.operations[tool + ".plan"] = plan;
    module.operations[tool + ".apply"] = [tool](const Json& input, web::Call& call) { return apply(tool, input, call); };
    addUndo(module, tool);
}

}

void addSort(web::Module& module) { add(module, "file.sort"); }
void addRules(web::Module& module) { add(module, "file.rules"); }

}
