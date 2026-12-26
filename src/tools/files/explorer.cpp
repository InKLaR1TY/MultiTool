#include "programs.h"

#include "shared/process_launch.h"

namespace mt::files {
namespace {

std::wstring explorerPath() {
    std::wstring folder(MAX_PATH, L'\0');
    folder.resize(GetSystemWindowsDirectoryW(folder.data(), MAX_PATH));
    return joined(folder, L"explorer.exe");
}

DWORD shellProcess() {
    DWORD process = 0;
    if (const auto window = GetShellWindow()) GetWindowThreadProcessId(window, &process);
    return process;
}

DWORD shutdownAndRestart(DWORD id) {
    const WinHandle process(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, id));
    if (!process) return ERROR_ACCESS_DENIED;
    if (folded(processes::imagePath(process.get())) != folded(explorerPath())) return ERROR_INVALID_PARAMETER;
    RM_UNIQUE_PROCESS target{id};
    FILETIME ended{}, kernel{}, user{};
    if (!GetProcessTimes(process.get(), &target.ProcessStartTime, &ended, &kernel, &user)) return GetLastError();
    DWORD session = 0;
    wchar_t key[CCH_RM_SESSION_KEY + 1]{};
    if (const auto code = RmStartSession(&session, 0, key)) return code;
    auto code = RmRegisterResources(session, 0, nullptr, 1, &target, 0, nullptr);
    if (!code) {
        code = RmShutdown(session, 0, nullptr);
        const auto restarted = RmRestart(session, 0, nullptr);
        if (!code) code = restarted;
    }
    RmEndSession(session);
    return code;
}

bool startExplorer() { return static_cast<bool>(launchProcess(explorerPath(), {})); }

bool waitForShell(DWORD milliseconds, DWORD before) {
    const auto end = GetTickCount64() + milliseconds;
    while (true) {
        const auto now = shell().process();
        if (now && now != before) return true;
        if (GetTickCount64() >= end) return now != 0;
        Sleep(50);
    }
}

}

Shell& shell() {
    static Shell current{shellProcess, shutdownAndRestart, startExplorer};
    return current;
}

Json restartExplorer(const Json&, web::Call&) {
    const auto before = shell().process();
    if (!before) return Json::Object{{"restarted", shell().start() && waitForShell(shell().wait, 0)}};
    const auto code = shell().shutdownAndRestart(before);
    logProgram("restarted", L"explorer.exe", code);
    if (!waitForShell(code ? 0 : shell().wait, before) && (!shell().start() || !waitForShell(shell().wait, 0))) throw web::ToolError("file.lockers.error.no_explorer");
    return Json::Object{{"restarted", shell().process() != before}};
}

}
