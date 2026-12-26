#include "palette/startup.h"
#include "shared/i18n.h"
#include "shared/log.h"
#include "shared/strings.h"
#include "shared/temp_marker.h"
#include "tasks.h"

#include <objbase.h>
#include <shellapi.h>

#include <memory>

namespace {

std::optional<mt::screenapp::Job> parse(int count, wchar_t** values) {
    mt::screenapp::Job job;
    for (int i = 1; i + 1 < count; i += 2) {
        const std::wstring_view name = values[i];
        const auto value = mt::wideToUtf8(values[i + 1]);
        if (!value) return std::nullopt;
        const auto number = [&] { return wcstoul(values[i + 1], nullptr, 10); };
        if (name == L"--action") job.action = *value;
        else if (name == L"--format") job.format = *value;
        else if (name == L"--delay") job.delay = static_cast<int>(std::min(number(), 60ul));
        else if (name == L"--after") job.after = number();
        else return std::nullopt;
    }
    return count % 2 && !job.action.empty() ? std::optional(job) : std::nullopt;
}

int start() {
    int count = 0;
    const std::unique_ptr<wchar_t*, decltype(&LocalFree)> values(CommandLineToArgvW(GetCommandLineW(), &count), LocalFree);
    if (!values) return 2;
    auto job = parse(count, values.get());
    if (!job) return 2;
    try {
        SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE))) return 1;
        const auto settings = mt::Settings::load();
        mt::setLanguage(settings.root["language"].asString());
        const auto& saved = settings.root["actionParams"][job->action];
        if (job->format.empty()) job->format = saved["format"].asString();
        if (job->delay < 0) job->delay = std::clamp(atoi(saved["delay"].asString().c_str()), 0, 60);
        mt::removeAbandonedTempFiles();
        return mt::screenapp::perform(settings, *job);
    } catch (const std::exception&) {
        mt::logEvent("screen.error.start", GetLastError());
        return 1;
    }
}

}

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) { ExitProcess(static_cast<UINT>(start())); }
