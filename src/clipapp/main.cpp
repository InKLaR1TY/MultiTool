#include "history.h"

#include "palette/window.h"
#include "platform/platform_internal.h"
#include "shared/i18n.h"
#include "shared/log.h"
#include "shared/strings.h"

#include <objbase.h>
#include <shellapi.h>

#include <atomic>
#include <memory>
#include <thread>

namespace {

using namespace mt;

constexpr int again = 4;

int captureNow(const Settings& settings, const clip::Origin& origin) {
    const auto& options = settings.root["clipboard"];
    if (!options["enabled"].asBool() || options["paused"].asBool()) return 0;
    if (!platform::waitForReplacement(5000)) return again;
    static std::atomic<bool> taken = false;
    std::thread([] {
        Sleep(8'000);
        if (!taken) TerminateProcess(GetCurrentProcess(), 3);
        Sleep(50'000);
        TerminateProcess(GetCurrentProcess(), 3);
    }).detach();
    const HWND owner = CreateWindowExW(0, L"STATIC", L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, nullptr, nullptr);
    const auto copied = clip::take(owner, clip::rulesFrom(settings.root), origin);
    taken = true;
    if (copied.state == clip::Taken::State::Busy || copied.state == clip::Taken::State::Changed) return again;
    if (copied.state != clip::Taken::State::Ok) return 0;
    const auto limits = clip::limitsFrom(settings.root);
    if (!clip::fits(copied.content, limits)) {
        logEvent("clip.error.large", ERROR_FILE_TOO_LARGE);
        return 0;
    }
    clip::Store store(clip::storeFolder());
    if (store.ready() && store.add(copied.content, copied.source, limits, copied.thumbnail)) return 0;
    logEvent("clip.error.store", GetLastError());
    return 1;
}

int pasteNext() {
    const WinHandle turn(CreateMutexW(nullptr, FALSE, L"Local\\MultiTool.Clip.Next"));
    if (!turn || WaitForSingleObject(turn.get(), 15'000) == WAIT_TIMEOUT) return 1;
    clip::Store store(clip::storeFolder());
    const auto id = store.nextQueued();
    if (!id) {
        screenapp::notify("clip.queue_empty");
        return 1;
    }
    std::size_t left = 0;
    const auto content = store.content(*id);
    if (!content) {
        store.dropQueued(*id);
        screenapp::notify("clip.error.store", {}, true);
        return 1;
    }
    const HWND owner = CreateWindowExW(0, L"STATIC", L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, nullptr, nullptr);
    const auto result = clipapp::Paster(GetForegroundWindow()).paste(owner, {*content}, false);
    if (result == clipapp::Pasted::Failed) return 1;
    store.dropQueued(*id, &left);
    if (result == clipapp::Pasted::Done) screenapp::pumpFor(350);
    if (!left) screenapp::notify("clip.queue_done");
    return 0;
}

int prune(const Settings& settings) {
    std::error_code error;
    if (!std::filesystem::exists(clip::storeFolder() / L"index.bin", error)) return 0;
    clip::Store store(clip::storeFolder());
    return store.ready() && store.prune(clip::limitsFrom(settings.root)) ? 0 : 1;
}

int clearAll() {
    if (MessageBoxW(nullptr, screenapp::label("clip.clear.ask").c_str(), L"MultiTool", MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2 | MB_SETFOREGROUND | MB_TOPMOST) != IDYES) return 0;
    clip::Store store(clip::storeFolder());
    const bool cleared = store.clear();
    screenapp::notify(cleared ? "clip.cleared" : "clip.error.store", {}, !cleared);
    return cleared ? 0 : 1;
}

int showHistory(Settings settings) {
    const WinHandle single(CreateMutexW(nullptr, FALSE, L"Local\\MultiTool.Clip.History"));
    if (!single || WaitForSingleObject(single.get(), 0) == WAIT_TIMEOUT) {
        if (const HWND shown = FindWindowW(L"MultiTool.Screen", screenapp::label("action.clip.history").c_str())) palette::forceForeground(shown);
        return 0;
    }
    const HWND target = GetForegroundWindow();
    clip::Store store(clip::storeFolder());
    if (!store.ready()) screenapp::notify("clip.error.store", {}, true);
    else store.prune(clip::limitsFrom(settings.root));
    clipapp::History(std::move(settings), store, target).run();
    return 0;
}

int start() {
    int count = 0;
    const std::unique_ptr<wchar_t*, decltype(&LocalFree)> values(CommandLineToArgvW(GetCommandLineW(), &count), LocalFree);
    if (!values || count < 3 || std::wstring_view(values.get()[1]) != L"--action") return 2;
    const std::wstring_view action = values.get()[2];
    DWORD after = 0;
    clip::Origin origin;
    for (int i = 3; i + 1 < count; i += 2) {
        const std::wstring_view name = values.get()[i];
        const wchar_t* value = values.get()[i + 1];
        if (name == L"--after") after = wcstoul(value, nullptr, 10);
        else if (name == L"--owner") origin.owner = value;
        else if (name == L"--front") origin.front = value;
        else if (name == L"--sequence") origin.sequence = wcstoul(value, nullptr, 10);
    }
    try {
        SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE))) return 1;
        auto settings = Settings::load();
        if (action == L"clip.capture") return captureNow(settings, origin);
        if (action == L"clip.prune") return prune(settings);
        setLanguage(settings.root["language"].asString());
        if (after) {
            const WinHandle parent(OpenProcess(SYNCHRONIZE, FALSE, after));
            if (parent) WaitForSingleObject(parent.get(), 1500);
            for (int i = 0; i < 20 && !GetForegroundWindow(); ++i) Sleep(15);
        }
        if (action == L"clip.history") return showHistory(std::move(settings));
        if (action == L"clip.next") return pasteNext();
        if (action == L"clip.clear") return clearAll();
        return 2;
    } catch (const std::exception&) {
        logEvent("clip.error.start", GetLastError());
        return 1;
    }
}

}

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) { ExitProcess(static_cast<UINT>(start())); }
