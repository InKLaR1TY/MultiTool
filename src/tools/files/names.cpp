#include "names.h"

#include "shared/strings.h"

#include <algorithm>
#include <deque>
#include <map>
#include <set>

namespace mt::files {
namespace {

bool reservedName(std::wstring_view name) {
    auto base = folded(name.substr(0, name.find(L'.')));
    while (!base.empty() && base.back() == L' ') base.pop_back();
    if (base == L"CON" || base == L"PRN" || base == L"AUX" || base == L"NUL" || base == L"CONIN$" || base == L"CONOUT$") return true;
    return base.size() == 4 && (base.starts_with(L"COM") || base.starts_with(L"LPT")) && std::wstring_view(L"123456789¹²³").find(base[3]) != std::wstring_view::npos;
}

std::wstring currentPath(const std::wstring& path, const std::map<std::wstring, std::wstring>& renamed) {
    const auto folder = folderOf(path);
    if (folder.size() <= 3 || folder == path) return path;
    const auto found = renamed.find(folded(folder));
    const auto parent = currentPath(folder, renamed);
    return joined(found == renamed.end() ? parent : joined(folderOf(parent), nameOf(found->second)), nameOf(path));
}

std::size_t depth(std::wstring_view path) { return static_cast<std::size_t>(std::ranges::count(path, L'\\')); }

}

std::string nameProblem(std::wstring_view name) {
    if (name.empty() || name == L"." || name == L"..") return "empty";
    if (name.size() > 255) return "long";
    if (std::ranges::any_of(name, [](wchar_t c) { return c < 32 || std::wstring_view(L"<>:\"/\\|?*").find(c) != std::wstring_view::npos; })) return "symbols";
    if (name.back() == L' ' || name.back() == L'.') return "ending";
    return reservedName(name) ? "reserved" : "";
}

std::vector<std::string> changeProblems(const std::vector<Change>& changes) {
    std::vector<std::string> problems(changes.size());
    std::vector<std::wstring> targets(changes.size());
    std::map<std::wstring, std::size_t> sources;
    std::map<std::wstring, std::vector<std::size_t>> wanted;
    std::vector<std::size_t> queue;
    const auto mark = [&](std::size_t index, const char* problem) {
        if (!problems[index].empty()) return;
        problems[index] = problem;
        queue.push_back(index);
    };
    for (std::size_t i = 0; i < changes.size(); ++i) {
        targets[i] = folded(changes[i].to);
        sources[folded(changes[i].from)] = i;
        wanted[targets[i]].push_back(i);
    }
    for (std::size_t i = 0; i < changes.size(); ++i) {
        if (!equalsIgnoreCase(folderOf(changes[i].from), folderOf(changes[i].to))) mark(i, "symbols");
        else if (const auto problem = nameProblem(nameOf(changes[i].to)); !problem.empty() && changes[i].from != changes[i].to) mark(i, problem.c_str());
        else if (!exists(changes[i].from)) mark(i, "missing");
    }
    for (const auto& [name, list] : wanted) if (list.size() > 1) for (const auto index : list) if (changes[index].from != changes[index].to) mark(index, "clash");
    for (std::size_t i = 0; i < changes.size(); ++i)
        if (changes[i].from != changes[i].to && !sources.contains(targets[i]) && exists(changes[i].to)) mark(i, "exists");
    while (!queue.empty()) {
        const auto stays = queue.back();
        queue.pop_back();
        if (const auto found = wanted.find(folded(changes[stays].from)); found != wanted.end())
            for (const auto index : found->second) if (index != stays) mark(index, "exists");
    }
    return problems;
}

Outcome renameAll(const std::vector<Change>& changes, Journal& journal, const web::Call& call) {
    struct Work {
        std::size_t index;
        std::wstring from, target;
        std::wstring now;
    };
    Outcome outcome;
    outcome.paths.resize(changes.size());
    std::map<std::size_t, std::vector<std::size_t>, std::greater<>> levels;
    for (std::size_t i = 0; i < changes.size(); ++i) {
        outcome.paths[i] = narrow(changes[i].from);
        if (changes[i].from != changes[i].to) levels[depth(changes[i].from)].push_back(i);
    }
    std::map<std::wstring, std::wstring> renamed;
    Meter meter(call, changes.size());
    for (const auto& [level, indexes] : levels) {
        std::map<std::wstring, Work> pending;
        for (const auto i : indexes) pending.emplace(folded(changes[i].from), Work{i, folded(changes[i].from), folded(changes[i].to), changes[i].from});
        std::map<std::wstring, std::wstring> waiting;
        std::deque<std::wstring> ready;
        for (const auto& [from, work] : pending) {
            if (work.target != from && pending.contains(work.target)) waiting[work.target] = from;
            else ready.push_back(from);
        }
        while (!pending.empty()) {
            if (call.stop.stop_requested()) outcome.cancelled = true;
            if (ready.empty()) {
                if (outcome.cancelled) break;
                auto& work = pending.begin()->second;
                const auto aside = joined(folderOf(work.now), L"~mt-" + wide(randomName()));
                if (const auto code = moveItem(work.now, aside, journal)) {
                    outcome.failed.push_back(failureOf(work.now, code));
                    const auto blocked = work.from;
                    pending.erase(blocked);
                    if (const auto next = waiting.find(blocked); next != waiting.end()) {
                        ready.push_back(next->second);
                        waiting.erase(next);
                    }
                    continue;
                }
                work.now = aside;
                if (const auto next = waiting.find(work.from); next != waiting.end()) {
                    ready.push_back(next->second);
                    waiting.erase(next);
                }
            }
            if (ready.empty()) break;
            const auto key = ready.front();
            ready.pop_front();
            const auto found = pending.find(key);
            if (found == pending.end()) continue;
            const auto work = found->second;
            const auto& change = changes[work.index];
            const bool aside = work.now != change.from;
            if (outcome.cancelled && !aside && std::ranges::none_of(pending, [&](const auto& item) { return item.second.now != changes[item.second.index].from; })) break;
            meter.at(change.from);
            const auto code = moveItem(work.now, change.to, journal);
            pending.erase(found);
            if (code) {
                outcome.failed.push_back(failureOf(change.from, code));
                if (aside && moveItem(work.now, change.from, journal)) outcome.paths[work.index] = narrow(work.now);
            } else {
                outcome.paths[work.index] = narrow(change.to);
                renamed[folded(change.from)] = change.to;
                ++outcome.done;
            }
            if (const auto next = waiting.find(key); next != waiting.end()) {
                ready.push_back(next->second);
                waiting.erase(next);
            }
            meter.add(1);
        }
        if (outcome.cancelled) break;
    }
    if (levels.size() > 1) for (auto& path : outcome.paths) path = narrow(currentPath(wide(path), renamed));
    return outcome;
}

}
