#include "cli.h"
#include "automation/run.h"
#include "shared/i18n.h"
#include "shared/paths.h"
#include "shared/process_launch.h"
#include "shared/settings.h"
#include "shared/strings.h"

#include <algorithm>
#include <cstdio>
#include <fcntl.h>
#include <io.h>
#include <iostream>
#include <sstream>

namespace mt {

void registerTextActions(ActionRegistry&);
void registerFileActions(ActionRegistry&);
void registerToolWindows(ActionRegistry&);

}

extern "C" void missingActionModule(mt::ActionRegistry&) {}
#pragma comment(linker, "/alternatename:?registerTextActions@mt@@YAXAEAVActionRegistry@1@@Z=missingActionModule")
#pragma comment(linker, "/alternatename:?registerFileActions@mt@@YAXAEAVActionRegistry@1@@Z=missingActionModule")
#pragma comment(linker, "/alternatename:?registerToolWindows@mt@@YAXAEAVActionRegistry@1@@Z=missingActionModule")

namespace {

using namespace mt;

bool writeOutput(FILE* file, DWORD stream, std::string_view text) {
    if (text.empty()) return true;
    const HANDLE handle = GetStdHandle(stream);
    DWORD mode = 0;
    if (GetConsoleMode(handle, &mode)) {
        const auto wide = utf8ToWide(text);
        if (!wide) return false;
        std::wstring_view pending = *wide;
        while (!pending.empty()) {
            DWORD written = 0;
            const auto size = static_cast<DWORD>(std::min<std::size_t>(pending.size(), 8192));
            if (!WriteConsoleW(handle, pending.data(), size, &written, nullptr) || !written) return false;
            pending.remove_prefix(written);
        }
        return true;
    }
    _setmode(_fileno(file), _O_BINARY);
    return std::fwrite(text.data(), 1, text.size(), file) == text.size() && std::fflush(file) == 0;
}

}

int wmain(int argc, wchar_t** argv) {
    using namespace mt;
    try {
        setLanguage(Settings::load().root["language"].asString());
        const StartProcess start = [](std::wstring_view executable, const auto& args, std::string& error) {
            return static_cast<bool>(launchProcess(executableDir() / executable, args, &error, {}, CREATE_NO_WINDOW));
        };
        std::vector<std::wstring_view> args(argv + 1, argv + argc);
        ActionRegistry actions;
        registerTextActions(actions);
        registerFileActions(actions);
        registerToolWindows(actions);
        registerUserActionsHere(actions, registerTextActions);
        _setmode(_fileno(stdin), _O_BINARY);
        std::ostringstream output;
        std::ostringstream errors;
        const int code = runCli(args, actions, localDataDir(), start,
            [&](std::string_view type) { return requestCore(type, start); }, std::cin, output, errors);
        const bool stdoutOk = writeOutput(stdout, STD_OUTPUT_HANDLE, output.view());
        const bool stderrOk = writeOutput(stderr, STD_ERROR_HANDLE, errors.view());
        return stdoutOk && stderrOk ? code : 1;
    } catch (const std::exception&) {
        writeOutput(stderr, STD_ERROR_HANDLE, tr("cli.error.failure") + "\n");
        return 1;
    }
}
