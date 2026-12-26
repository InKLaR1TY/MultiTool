#include "process_launch.h"
#include "win_error.h"

namespace mt {

std::wstring quoteArgument(std::wstring_view arg) {
    std::wstring line = L"\"";
    std::size_t slashes = 0;
    for (const wchar_t ch : arg) {
        if (ch == L'\\') {
            ++slashes;
            continue;
        }
        if (ch == L'"') line.append(slashes + 1, L'\\');
        line.append(slashes, L'\\');
        slashes = 0;
        line += ch;
    }
    line.append(slashes * 2, L'\\');
    return line + L'"';
}

WinHandle launchProcess(const std::filesystem::path& executable, const std::vector<std::wstring>& arguments,
    std::string* error, const std::filesystem::path& workingDir, DWORD flags) {
    if (error) error->clear();
    const auto invalidPath = [](const std::filesystem::path& path) {
        return !path.is_absolute() || path.native().find(L'\0') != std::wstring::npos;
    };
    if (invalidPath(executable) || (!workingDir.empty() && invalidPath(workingDir))) {
        reportWinError(error, "process.path", ERROR_INVALID_NAME);
        return {};
    }
    if ((flags & CREATE_SUSPENDED) != 0) {
        reportWinError(error, "process.flags", ERROR_INVALID_PARAMETER);
        return {};
    }
    std::wstring command;
    command += quoteArgument(executable.native());
    for (const auto& argument : arguments) {
        if (argument.find(L'\0') != std::wstring::npos) {
            reportWinError(error, "process.argument", ERROR_INVALID_PARAMETER);
            return {};
        }
        command += L' ';
        command += quoteArgument(argument);
    }

    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_FORCEOFFFEEDBACK;
    PROCESS_INFORMATION process{};
    if (!CreateProcessW(executable.c_str(), command.data(), nullptr, nullptr, FALSE, flags, nullptr,
        workingDir.empty() ? nullptr : workingDir.c_str(), &startup, &process)) {
        reportWinError(error, "process.launch");
        return {};
    }
    CloseHandle(process.hThread);
    return WinHandle(process.hProcess);
}

std::wstring windowProgram(HWND window) {
    DWORD id = 0;
    if (window) GetWindowThreadProcessId(window, &id);
    const WinHandle process(id ? OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, id) : nullptr);
    std::wstring path(1024, L'\0');
    auto size = static_cast<DWORD>(path.size());
    if (!process) return {};
    if (!QueryFullProcessImageNameW(process.get(), 0, path.data(), &size)) {
        path.resize(32768);
        size = static_cast<DWORD>(path.size());
        if (!QueryFullProcessImageNameW(process.get(), 0, path.data(), &size)) return {};
    }
    path.resize(size);
    return std::filesystem::path(path).filename().native();
}

}
