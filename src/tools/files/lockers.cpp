#include "freeing.h"
#include "programs.h"
#include "refusals.h"

#include <shellapi.h>

#include <algorithm>
#include <mutex>

namespace mt::files {
namespace {

constexpr std::size_t largest = 5000, mostAtOnce = 20;
constexpr DWORD politeWait = 5000, forcedWait = 3000;

struct Known {
    DWORD id;
    std::int64_t started;
    std::wstring exe;
};

struct Remembered {
    std::mutex mutex;
    std::vector<Known> list;
};

Remembered& remembered() {
    static Remembered current;
    return current;
}

Json find(const Json& input, web::Call& call) {
    Skipped skipped;
    const auto paths = pathsFrom(input["paths"]);
    const auto places = placesOf(paths, largest, skipped, call);
    auto held = heldBy(places, call);
    const auto programs = programsOf(std::move(held.holders));
    Json::Array items, reasons;
    std::vector<Known> list;
    for (const auto& program : programs) {
        list.push_back({program.holder.id, program.holder.started, program.exe});
        items.push_back(programJson(program));
    }
    for (const auto& path : paths) {
        web::stopIfAsked(call);
        if (reasons.size() == 200) break;
        Json::Array keys;
        for (const auto& key : refusalsOf(path)) if (key != "busy" || programs.empty()) keys.emplace_back(key);
        if (!keys.empty()) reasons.push_back(Json::Object{{"path", narrow(path)}, {"keys", std::move(keys)}});
    }
    {
        const std::lock_guard lock(remembered().mutex);
        remembered().list = std::move(list);
    }
    return Json::Object{{"items", std::move(items)}, {"reasons", std::move(reasons)}, {"places", places.size()}, {"cut", places.cut}, {"partial", held.partial}, {"skipped", skipped.json()}};
}

Json finish(const Json& input, web::Call& call, bool forced) {
    struct Target { Known known; WinHandle process; std::string key; };
    const auto& items = input["items"].asArray();
    if (items.empty()) throw web::ToolError("tools.error.input");
    if (items.size() > mostAtOnce) throw web::ToolError("file.lockers.error.too_many_programs");
    web::stopIfAsked(call);
    std::vector<Target> targets;
    for (const auto& item : items) {
        Target target{{static_cast<DWORD>(item["id"].asInt()), 0, {}}, {}, {}};
        {
            const std::lock_guard lock(remembered().mutex);
            const auto& list = remembered().list;
            const auto found = std::ranges::find_if(list, [&](const auto& known) { return known.id == target.known.id && std::to_string(known.started) == item["started"].asString(); });
            if (found == list.end()) target.key = "file.lockers.error.gone";
            else target.known = *found;
        }
        if (target.key.empty()) try {
            target.process = openProgram(target.known.id, target.known.started, forced);
        } catch (const web::ToolError& error) {
            target.key = error.key;
        }
        targets.push_back(std::move(target));
    }
    for (auto& target : targets) {
        if (!target.key.empty()) continue;
        if (!forced) {
            if (!processes::askToClose(target.known.id)) target.key = "file.lockers.error.no_window";
        } else if (!TerminateProcess(target.process.get(), 1) && WaitForSingleObject(target.process.get(), 0) != WAIT_OBJECT_0) target.key = "file.lockers.error.elevated";
    }
    const auto end = GetTickCount64() + (forced ? forcedWait : politeWait);
    bool cancelled = false;
    Json::Array results;
    for (auto& target : targets) {
        bool closed = false;
        if (target.key.empty()) {
            const auto now = GetTickCount64();
            try {
                closed = goneWithin(target.process.get(), !cancelled && now < end ? static_cast<DWORD>(end - now) : 0, call);
            } catch (const web::ToolError&) {
                cancelled = true;
                closed = WaitForSingleObject(target.process.get(), 0) == WAIT_OBJECT_0;
            }
            logProgram(forced ? "ended" : "closed", target.known.exe, closed ? ERROR_SUCCESS : ERROR_TIMEOUT);
        }
        results.push_back(Json::Object{{"id", target.known.id}, {"closed", closed}, {"key", target.key}});
    }
    return Json::Object{{"items", std::move(results)}, {"cancelled", cancelled}};
}

Json taskManager(const Json&, web::Call& call) {
    std::wstring folder(MAX_PATH, L'\0');
    folder.resize(GetSystemDirectoryW(folder.data(), MAX_PATH));
    if (reinterpret_cast<INT_PTR>(ShellExecuteW(call.window, nullptr, joined(folder, L"taskmgr.exe").c_str(), nullptr, nullptr, SW_SHOWNORMAL)) <= 32) throw web::ToolError("tools.error.failed", "taskmgr.exe");
    return Json::Object{};
}

}

void addLockers(web::Module& module) {
    module.operations["file.lockers.find"] = find;
    module.operations["file.lockers.close"] = [](const Json& input, web::Call& call) { return finish(input, call, false); };
    module.operations["file.lockers.end"] = [](const Json& input, web::Call& call) { return finish(input, call, true); };
    module.operations["file.lockers.plan"] = planFreeing;
    module.operations["file.lockers.free"] = freeAndRecycle;
    module.operations["file.lockers.explorer"] = restartExplorer;
    module.operations["file.lockers.task_manager"] = taskManager;
}

}
