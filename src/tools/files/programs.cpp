#include "programs.h"

#include "shared/log.h"

#include <algorithm>

namespace mt::files {

std::vector<Program> programsOf(std::vector<Holder> holders) {
    std::vector<Program> programs;
    if (holders.empty()) return programs;
    const auto running = processes::snapshot();
    const auto windows = processes::windows();
    const auto services = processes::services();
    for (auto& holder : holders) {
        const auto process = running.find(holder.id);
        if (process == running.end() || process->second.created != holder.started) continue;
        Program program;
        program.facts = processes::factsOf(process->second, running, services);
        program.protection = processes::protection(program.facts);
        program.memory = process->second.memory;
        program.exe = process->second.name.empty() ? nameOf(program.facts.path) : process->second.name;
        program.title = processes::descriptionOf(program.facts.path);
        if (program.title.empty()) program.title = program.exe.empty() ? holder.name : program.exe;
        if (const auto found = windows.find(holder.id); found != windows.end()) program.windows = found->second;
        if (const auto found = services.names.find(holder.id); found != services.names.end()) program.services = found->second;
        program.holder = std::move(holder);
        programs.push_back(std::move(program));
    }
    return programs;
}

Json programJson(const Program& program) {
    Json::Array files, services, titles;
    for (const auto& title : program.windows.titles) {
        if (titles.size() == 5) break;
        titles.emplace_back(narrow(title));
    }
    for (const auto& file : program.holder.files) {
        if (files.size() == 200) break;
        files.emplace_back(narrow(file));
    }
    for (const auto& service : program.services) services.emplace_back(narrow(service));
    return Json::Object{{"id", program.holder.id}, {"started", std::to_string(program.holder.started)}, {"since", milliseconds(program.holder.started)}, {"name", narrow(program.title)}, {"exe", narrow(program.exe)},
        {"program", narrow(program.facts.path)}, {"window", narrow(program.windows.title)}, {"windows", program.windows.closable.size()}, {"titles", std::move(titles)}, {"memory", program.memory}, {"files", std::move(files)}, {"held", program.holder.files.size()}, {"services", std::move(services)},
        {"closable", !program.windows.closable.empty()}, {"protection", program.protection}};
}

WinHandle openProgram(DWORD id, std::int64_t started, bool ending) {
    const auto error = [](std::string_view name) { return web::ToolError("file.lockers.error." + std::string(name)); };
    const auto running = processes::snapshot();
    const auto found = running.find(id);
    if (found == running.end() || found->second.created != started) throw error("gone");
    const auto facts = processes::factsOf(found->second, running, processes::services());
    if (const auto reason = processes::protection(facts); !reason.empty()) throw error(reason);
    WinHandle process(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE | (ending ? PROCESS_TERMINATE : 0), FALSE, id));
    if (!process) throw error(GetLastError() == ERROR_ACCESS_DENIED ? "elevated" : "gone");
    if (processes::startOf(process.get()) != started || folded(processes::imagePath(process.get())) != folded(facts.path)) throw error("gone");
    return process;
}

bool goneWithin(HANDLE process, DWORD milliseconds, const web::Call& call) {
    const auto end = GetTickCount64() + milliseconds;
    while (WaitForSingleObject(process, 50) != WAIT_OBJECT_0) {
        web::stopIfAsked(call);
        if (GetTickCount64() >= end) return false;
    }
    return true;
}

void logProgram(std::string_view what, const std::wstring& exe, DWORD code) {
    auto key = "files." + std::string(what) + ".";
    for (const auto letter : exe) {
        if (key.size() == 64) break;
        const auto lower = letter >= L'A' && letter <= L'Z' ? static_cast<wchar_t>(letter + 32) : letter;
        key += (lower >= L'a' && lower <= L'z') || (lower >= L'0' && lower <= L'9') || lower == L'.' ? static_cast<char>(lower) : '_';
    }
    logEvent(key, code);
}

}
