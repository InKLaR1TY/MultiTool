#include "freeing.h"

#include "contents.h"
#include "programs.h"
#include "refusals.h"

#include "shared/log.h"

#include <algorithm>
#include <map>
#include <mutex>
#include <set>

namespace mt::files {
namespace {

constexpr std::size_t mostChanges = 200, mostPrograms = 20, mostPlaces = 20000, manyFiles = 1000, mostPlans = 8;

struct Plan {
    ULONGLONG made = 0;
    Contents contents;
    std::vector<Program> closing, watching;
    Json::Array blockers, changes;
    bool partial = false;
};

struct Identity {
    DWORD id;
    std::string started;
};

struct Plans {
    std::mutex mutex;
    std::map<std::string, Plan> waiting;
};

Plans& plans() {
    static Plans current;
    return current;
}

bool same(const Program& left, const Program& right) {
    return left.holder.id == right.holder.id && left.holder.started == right.holder.started && folded(left.facts.path) == folded(right.facts.path);
}

bool forcedOnly(const Program& program) { return program.windows.closable.empty(); }

bool contains(const std::vector<Identity>& list, const Program& program) {
    return std::ranges::any_of(list, [&](const auto& item) { return item.id == program.holder.id && item.started == std::to_string(program.holder.started); });
}

Json::Array changesBetween(const Contents& before, const Contents& now) {
    Json::Array list;
    const auto add = [&](const Target& target, const char* kind) { if (list.size() < mostChanges) list.push_back(Json::Object{{"path", narrow(target.path)}, {"kind", kind}}); };
    auto old = before.targets.begin();
    for (const auto& target : now.targets) {
        while (old != before.targets.end() && old->path < target.path) add(*old++, "gone");
        if (old == before.targets.end() || old->path != target.path) add(target, "new");
        else {
            if (old->id != target.id || old->folder != target.folder) add(target, "replaced");
            else if (!(*old == target)) add(target, "changed");
            ++old;
        }
    }
    while (old != before.targets.end()) add(*old++, "gone");
    return list;
}

std::optional<std::wstring> obstacle(const Program& program, const Contents& contents, const std::set<std::wstring>& ordinary) {
    if (program.holder.files.empty()) return std::wstring();
    for (const auto& path : program.holder.files) {
        if (std::ranges::find(contents.roots, path) == contents.roots.end()) return path;
        if (busy(path) && !ordinary.contains(path)) return path;
        const auto target = std::ranges::find(contents.targets, path, &Target::path);
        if (target != contents.targets.end() && !target->folder && mapsFile(program.holder.id, path)) return path;
    }
    return std::nullopt;
}

bool sameContents(const Plan& before, const Plan& now) {
    std::set<std::wstring> written;
    for (const auto& program : before.closing) for (const auto& file : program.holder.files) written.insert(folded(file));
    return std::ranges::equal(before.contents.targets, now.contents.targets, [&](const Target& left, const Target& right) {
        return left == right || (left.path == right.path && !left.id.empty() && left.id == right.id && left.folder == right.folder && written.contains(folded(left.path)));
    });
}

Plan makePlan(const std::vector<std::wstring>& paths, const web::Call& call) {
    if (paths.empty()) throw web::ToolError("tools.error.input");
    Plan plan;
    plan.made = GetTickCount64();
    plan.contents = contentsOf(paths, call);
    for (const auto& problem : plan.contents.problems) plan.blockers.push_back(problem);
    Places places;
    for (const auto& target : plan.contents.targets) (target.folder ? places.folders : places.files).push_back(target.path);
    if (places.size() > mostPlaces) {
        plan.blockers.push_back(failureOf(plan.contents.roots.front(), web::ToolError("file.lockers.error.too_many_files")));
        return plan;
    }
    auto held = heldBy(places, call);
    plan.partial = held.partial;
    auto programs = programsOf(std::move(held.holders));
    std::set<std::wstring> ordinary, all;
    bool vague = false;
    for (const auto& program : programs) {
        vague |= program.holder.files.empty();
        all.insert(program.holder.files.begin(), program.holder.files.end());
        if (program.protection.empty()) ordinary.insert(program.holder.files.begin(), program.holder.files.end());
    }
    for (auto& program : programs) {
        if (program.protection.empty()) plan.closing.push_back(std::move(program));
        else if (const auto path = obstacle(program, plan.contents, ordinary)) {
            auto blocker = programJson(program);
            blocker["key"] = "file.lockers.error." + program.protection;
            blocker["path"] = narrow(*path);
            plan.blockers.push_back(std::move(blocker));
        } else plan.watching.push_back(std::move(program));
    }
    const auto unseen = [&](const std::wstring& path) {
        const auto code = deletable(path);
        if (code == ERROR_ACCESS_DENIED) plan.blockers.push_back(failureOf(path, code));
        else if ((code == ERROR_SHARING_VIOLATION || code == ERROR_LOCK_VIOLATION) && !vague && !all.contains(path)) plan.blockers.push_back(failureOf(path, web::ToolError("file.lockers.error.hidden")));
    };
    for (const auto& root : plan.contents.roots) unseen(root);
    if (plan.partial && !vague) for (const auto& folder : places.folders) {
        web::stopIfAsked(call);
        if (std::ranges::find(plan.contents.roots, folder) == plan.contents.roots.end() && busy(folder) && !all.contains(folder)) unseen(folder);
    }
    if (plan.closing.size() > mostPrograms) plan.blockers.push_back(failureOf(plan.contents.roots.front(), web::ToolError("file.lockers.error.too_many_programs")));
    return plan;
}

Json listOf(const std::vector<Program>& programs) {
    Json::Array list;
    for (const auto& program : programs) list.push_back(programJson(program));
    return Json(std::move(list));
}

Json planJson(const Plan& plan, const std::string& id) {
    Json::Array roots;
    for (const auto& root : plan.contents.roots) roots.emplace_back(narrow(root));
    return Json::Object{{"id", id}, {"roots", std::move(roots)}, {"files", plan.contents.files}, {"folders", plan.contents.folders}, {"size", plan.contents.bytes}, {"many", plan.contents.files > manyFiles}, {"partial", plan.partial},
        {"changes", plan.changes}, {"programs", listOf(plan.closing)}, {"watching", listOf(plan.watching)}, {"blockers", plan.blockers}};
}

Json published(Plan plan) {
    if (!plan.blockers.empty()) return planJson(plan, {});
    const auto id = randomName() + randomName();
    auto result = planJson(plan, id);
    auto& all = plans();
    const std::lock_guard lock(all.mutex);
    std::erase_if(all.waiting, [](const auto& item) { return GetTickCount64() - item.second.made > freeingLimits().life; });
    if (all.waiting.size() >= mostPlans) all.waiting.clear();
    all.waiting.emplace(id, std::move(plan));
    return result;
}

Plan taken(const std::string& id) {
    auto& all = plans();
    const std::lock_guard lock(all.mutex);
    auto found = all.waiting.extract(id);
    if (found.empty() || GetTickCount64() - found.mapped().made > freeingLimits().life) throw web::ToolError("file.lockers.error.expired");
    return std::move(found.mapped());
}

class Freeing {
public:
    Freeing(Plan plan, std::vector<Identity> allowed, web::Call& call) : plan_(std::move(plan)), allowed_(std::move(allowed)), call_(call) {}

    Json run() {
        const auto known = plan_.contents;
        if (auto stop = recheck()) return std::move(*stop);
        std::vector<Open> open;
        for (const auto& program : plan_.closing) open.push_back({&program, openProgram(program.holder.id, program.holder.started, true)});
        try {
            if (auto left = close(open); !left.empty()) return result("waiting", std::move(left));
            web::stopIfAsked(call_);
            if (!closed_.empty()) if (auto stop = settled(known)) return std::move(*stop);
        } catch (const web::ToolError& error) {
            if (error.key != "tools.error.cancelled") throw;
            for (auto& item : open) if (!item.done && WaitForSingleObject(item.process.get(), 0) == WAIT_OBJECT_0) finished(item, "closed", 0);
            return result("cancelled");
        }
        return recycled();
    }

private:
    struct Open {
        const Program* program;
        WinHandle process;
        bool done = false;
    };

    Json again(const char* state, Plan now) const {
        auto answer = result(state);
        answer["plan"] = published(std::move(now));
        return answer;
    }

    std::optional<Json> settled(const Contents& before) {
        const auto end = GetTickCount64() + freeingLimits().recycling;
        auto now = makePlan(plan_.contents.roots, call_);
        while (!now.blockers.empty() && GetTickCount64() < end) {
            web::stopIfAsked(call_);
            Sleep(300);
            now = makePlan(plan_.contents.roots, call_);
        }
        now.changes = changesBetween(before, now.contents);
        std::erase_if(now.changes, [](const Json& change) { return change["kind"].asString() == "gone"; });
        if (!now.blockers.empty()) return again("blocked", std::move(now));
        if (!now.changes.empty()) return again("changed", std::move(now));
        if (!now.closing.empty()) return again("new", std::move(now));
        plan_ = std::move(now);
        return std::nullopt;
    }

    std::optional<Json> recheck() {
        auto now = makePlan(plan_.contents.roots, call_);
        if (!now.blockers.empty()) return again("blocked", std::move(now));
        if (!sameContents(plan_, now)) {
            now.changes = changesBetween(plan_.contents, now.contents);
            return again("changed", std::move(now));
        }
        for (const auto& program : now.closing)
            if (std::ranges::none_of(plan_.closing, [&](const auto& known) { return same(known, program); })) return again("new", std::move(now));
        if (std::ranges::any_of(now.closing, [&](const auto& program) { return forcedOnly(program) && !contains(allowed_, program); })) return again("force", std::move(now));
        plan_.closing = std::move(now.closing);
        return std::nullopt;
    }

    void finished(Open& item, std::string_view what, DWORD code) {
        item.done = true;
        logProgram(what, item.program->exe, code);
        closed_.emplace_back(narrow(item.program->title));
    }

    Json::Array names(const std::vector<Open>& open) const {
        Json::Array left;
        for (const auto& item : open) if (!item.done) left.emplace_back(narrow(item.program->windows.title.empty() ? item.program->title : item.program->title + L": " + item.program->windows.title));
        return left;
    }

    static Json::Array left(const std::vector<Open>& open, bool windowed) {
        Json::Array list;
        for (const auto& item : open) if (!item.done && !(windowed && forcedOnly(*item.program))) list.push_back(programJson(*item.program));
        return list;
    }

    Json::Array close(std::vector<Open>& open) {
        bool asked = false;
        for (const auto& item : open) if (!forcedOnly(*item.program)) asked |= processes::askToClose(item.program->holder.id) > 0;
        const auto end = GetTickCount64() + (asked ? freeingLimits().closing : 0);
        while (true) {
            bool waiting = false;
            for (auto& item : open) {
                if (item.done) continue;
                if (WaitForSingleObject(item.process.get(), 0) == WAIT_OBJECT_0) finished(item, "closed", 0);
                else waiting |= !forcedOnly(*item.program);
            }
            const auto now = GetTickCount64();
            if (!waiting || now >= end) break;
            web::stopIfAsked(call_);
            if (call_.progress) call_.progress(Json::Object{{"stage", "closing"}, {"left", static_cast<std::int64_t>((end - now + 999) / 1000)}, {"names", names(open)}});
            Sleep(100);
        }
        if (std::ranges::any_of(open, [](const auto& item) { return !item.done && !forcedOnly(*item.program); })) return left(open, true);
        for (auto& item : open) {
            if (item.done) continue;
            web::stopIfAsked(call_);
            const auto windows = processes::windows();
            const auto found = windows.find(item.program->holder.id);
            if (!contains(allowed_, *item.program) || (found != windows.end() && !found->second.closable.empty())) continue;
            const auto code = TerminateProcess(item.process.get(), 1) ? ERROR_SUCCESS : GetLastError();
            if (WaitForSingleObject(item.process.get(), freeingLimits().ending) == WAIT_OBJECT_0) finished(item, "ended", code);
            else logProgram("ended", item.program->exe, code ? code : ERROR_TIMEOUT);
        }
        return left(open, false);
    }

    std::optional<web::ToolError> replaced(const std::wstring& root) const {
        const auto known = std::ranges::find(plan_.contents.targets, root, &Target::path);
        const auto entry = describe(root);
        if (!entry) return web::ToolError("tools.error.path");
        if (known == plan_.contents.targets.end() || known->folder != entry->folder() || entry->link() || known->id != identity(root).value_or(std::string())) return web::ToolError("files.error.changed");
        if (const auto place = neverDelete(root)) return web::ToolError(*place);
        return std::nullopt;
    }

    Json recycled() {
        if (call_.progress) call_.progress(Json::Object{{"stage", "recycling"}, {"left", 0}, {"names", Json::Array{}}});
        std::vector<std::wstring> left;
        Json::Array failed, removed;
        for (const auto& root : plan_.contents.roots) {
            if (const auto problem = replaced(root)) failed.push_back(failureOf(root, *problem));
            else left.push_back(root);
        }
        const web::Call quiet{call_.stop, [](const Json&) {}, call_.window, call_.target};
        const auto end = GetTickCount64() + freeingLimits().recycling;
        while (!left.empty()) {
            const auto problems = recycle(left, quiet);
            std::vector<std::wstring> again;
            const bool late = GetTickCount64() >= end || call_.stop.stop_requested();
            for (const auto& path : left) {
                if (!exists(path)) {
                    removed.emplace_back(narrow(path));
                    continue;
                }
                const auto found = std::ranges::find_if(problems, [&](const Json& item) { return item["path"].asString() == narrow(path); });
                auto problem = found == problems.end() ? failureOf(path, ERROR_SHARING_VIOLATION) : *found;
                const auto key = problem["key"].asString();
                if (key == "files.error.denied" && deletable(path) != ERROR_ACCESS_DENIED) problem = failureOf(path, web::ToolError("file.lockers.error.still_open"));
                if (!late && (key == "files.error.in_use" || key == "files.error.denied")) again.push_back(path);
                else failed.push_back(problem);
            }
            left = std::move(again);
            if (!left.empty()) Sleep(300);
        }
        logEvent("files.freed", static_cast<unsigned long>(removed.size()));
        if (!failed.empty()) logEvent("files.freed.failed", static_cast<unsigned long>(failed.size()));
        auto answer = result("done");
        answer["removed"] = std::move(removed);
        answer["failed"] = std::move(failed);
        return answer;
    }

    Json result(const char* state, Json::Array waiting = {}) const {
        return Json::Object{{"state", state}, {"closed", closed_}, {"waiting", std::move(waiting)}, {"removed", Json::Array{}}, {"failed", Json::Array{}}};
    }

    Plan plan_;
    std::vector<Identity> allowed_;
    web::Call& call_;
    Json::Array closed_;
};

}

FreeingLimits& freeingLimits() {
    static FreeingLimits current;
    return current;
}

Json planFreeing(const Json& input, web::Call& call) { return published(makePlan(pathsFrom(input["paths"]), call)); }

Json freeAndRecycle(const Json& input, web::Call& call) {
    if (!input["plan"].isString() || !input["end"].isArray() || !input["many"].isBool()) throw web::ToolError("tools.error.input");
    auto plan = taken(input["plan"].asString());
    if (plan.contents.files > manyFiles && !input["many"].asBool()) throw web::ToolError("file.lockers.error.many");
    std::vector<Identity> allowed;
    for (const auto& item : input["end"].asArray()) allowed.push_back({static_cast<DWORD>(item["id"].asInt()), item["started"].asString()});
    const auto consented = std::ranges::count_if(plan.closing, [&](const auto& program) { return forcedOnly(program) && contains(allowed, program); });
    if (static_cast<std::size_t>(consented) != allowed.size()) throw web::ToolError("tools.error.input");
    return Freeing(std::move(plan), std::move(allowed), call).run();
}

}
