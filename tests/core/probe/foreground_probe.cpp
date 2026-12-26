#include "system.h"

#include "win_handle.h"

#include <array>
#include <cstdio>
#include <cwchar>
#include <string>

using namespace mt;

namespace {

bool allowed(DWORD process) { return AllowSetForegroundWindow(process) != FALSE; }

bool nudge() {
    INPUT input{};
    input.type = INPUT_MOUSE;
    return SendInput(1, &input, sizeof(input)) == 1;
}

int answerCommands() {
    const HANDLE input = GetStdHandle(STD_INPUT_HANDLE);
    const HANDLE output = GetStdHandle(STD_OUTPUT_HANDLE);
    char command = 0;
    DWORD count = 0;
    while (ReadFile(input, &command, 1, &count, nullptr) && count) {
        const char reply = (command == 'n' ? nudge() : allowed(GetCurrentProcessId())) ? '1' : '0';
        WriteFile(output, &reply, 1, &count, nullptr);
    }
    return 0;
}

class Peer {
public:
    Peer() {
        SECURITY_ATTRIBUTES inherit{sizeof(inherit), nullptr, TRUE};
        HANDLE childInput = nullptr, commands = nullptr, replies = nullptr, childOutput = nullptr;
        CreatePipe(&childInput, &commands, &inherit, 0);
        CreatePipe(&replies, &childOutput, &inherit, 0);
        commands_.reset(commands);
        replies_.reset(replies);
        SetHandleInformation(commands, HANDLE_FLAG_INHERIT, 0);
        SetHandleInformation(replies, HANDLE_FLAG_INHERIT, 0);
        const WinHandle ownedInput(childInput), ownedOutput(childOutput);
        std::array<wchar_t, 32768> path{};
        GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
        std::wstring line = L"\"" + std::wstring(path.data()) + L"\" --peer";
        STARTUPINFOW startup{};
        startup.cb = sizeof(startup);
        startup.dwFlags = STARTF_USESTDHANDLES;
        startup.hStdInput = childInput;
        startup.hStdOutput = childOutput;
        PROCESS_INFORMATION info{};
        if (CreateProcessW(path.data(), line.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr, &startup, &info)) {
            CloseHandle(info.hThread);
            process.reset(info.hProcess);
        }
    }

    bool ask(char command) const {
        DWORD count = 0;
        char reply = '0';
        WriteFile(commands_.get(), &command, 1, &count, nullptr);
        ReadFile(replies_.get(), &reply, 1, &count, nullptr);
        return reply == '1';
    }

    WinHandle process;

private:
    WinHandle commands_;
    WinHandle replies_;
};

}

int wmain(int argc, wchar_t** argv) {
    if (argc > 1 && std::wcscmp(argv[1], L"--peer") == 0) return answerCommands();
    const Peer palette;
    const Peer other;
    if (!palette.process || !other.process) return 1;
    const int limit = argc > 1 ? _wtoi(argv[1]) : 60;
    int waited = 0;
    while (waited < limit && (palette.ask('f') || allowed(GetCurrentProcessId()))) {
        Sleep(1000);
        ++waited;
    }
    std::printf("startup_right_lost_after_s=%d\n", waited);
    std::fflush(stdout);
    int confirmed = 0;
    for (int round = 0; round < 5; ++round) {
        other.ask('n');
        const HWND before = GetForegroundWindow();
        const bool core = allowed(GetProcessId(palette.process.get()));
        const bool paletteBefore = palette.ask('f');
        const bool granted = core::grantForeground(palette.process.get());
        Sleep(150);
        const bool paletteAfter = palette.ask('f');
        const bool strangerAfter = other.ask('f');
        const bool unchanged = GetForegroundWindow() == before;
        std::printf("core_without_nudge=%d palette_without_grant=%d granted=%d palette_after_150ms=%d stranger=%d foreground_unchanged=%d\n",
            core, paletteBefore, granted, paletteAfter, strangerAfter, unchanged);
        confirmed += !core && (round || !paletteBefore) && granted && paletteAfter && !strangerAfter && unchanged;
    }
    std::printf("confirmed=%d/5\n", confirmed);
    return confirmed == 5 ? 0 : 1;
}
