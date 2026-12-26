#include "app.h"
#include "startup.h"

#include "shared/log.h"

#include <objbase.h>
#include <shellapi.h>

namespace {

int start() {
    using namespace mt::palette;
    int count = 0;
    const auto argv = CommandLineToArgvW(GetCommandLineW(), &count);
    if (!argv) return 2;
    const std::unique_ptr<wchar_t*, decltype(&LocalFree)> owned(argv, LocalFree);
    const auto options = parseOptions({argv + 1, argv + count});
    if (!options) return 2;
    try {
        auto settings = mt::Settings::load();
        if (!extensionsAllowed(settings, screenReaderRunning()) && !blockExtensions()) {
            mt::logEvent("palette.extensions", GetLastError());
        }
        SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        const auto apartment = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
        if (FAILED(apartment)) return 1;
        if (!options->renderTest.empty()) return renderTest(options->renderTest);
        return (new App(*options, std::move(settings)))->run();
    } catch (const std::exception&) {
        mt::logEvent("palette.error.start", GetLastError());
        return 1;
    }
}

}

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) { ExitProcess(static_cast<UINT>(start())); }
