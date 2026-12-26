#pragma once

#include "holders.h"

#include "processes/protection.h"

namespace mt::files {

struct Program {
    Holder holder;
    processes::Facts facts;
    processes::Windows windows;
    std::wstring exe, title;
    std::vector<std::wstring> services;
    std::uint64_t memory = 0;
    std::string protection;
};

std::vector<Program> programsOf(std::vector<Holder> holders);
Json programJson(const Program& program);
WinHandle openProgram(DWORD id, std::int64_t started, bool ending);
bool goneWithin(HANDLE process, DWORD milliseconds, const web::Call& call);
void logProgram(std::string_view what, const std::wstring& exe, DWORD code);
Json restartExplorer(const Json& input, web::Call& call);

struct Shell {
    std::function<DWORD()> process;
    std::function<DWORD(DWORD)> shutdownAndRestart;
    std::function<bool()> start;
    DWORD wait = 10000;
};
Shell& shell();

}
