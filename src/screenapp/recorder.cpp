#include "bar.h"
#include "screen/capture.h"
#include "screen/record.h"
#include "shared/i18n.h"
#include "shared/ipc.h"
#include "shared/log.h"
#include "shared/temp_marker.h"
#include "tasks.h"

#include <shellapi.h>

#include <format>

namespace mt::screenapp {
namespace {

bool recycle(const std::filesystem::path& file) {
    auto from = file.native();
    from.push_back(L'\0');
    SHFILEOPSTRUCTW operation{};
    operation.wFunc = FO_DELETE;
    operation.pFrom = from.c_str();
    operation.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_NOERRORUI | FOF_SILENT;
    return SHFileOperationW(&operation) == 0 && !operation.fAnyOperationsAborted;
}

}

bool stopRecording() {
    const WinHandle event(OpenEventW(EVENT_MODIFY_STATE, FALSE, recordStopName().c_str()));
    return event && SetEvent(event.get());
}

void record(const Settings& settings, RECT area, std::string_view format, const std::filesystem::path& ffmpeg) {
    area = screen::evenArea(area);
    if (area.right - area.left < 16 || area.bottom - area.top < 16) return notify("screen.error.small", {}, true);
    WinHandle stop(CreateEventW(nullptr, TRUE, FALSE, recordStopName().c_str()));
    if (!stop || GetLastError() == ERROR_ALREADY_EXISTS) return;
    const bool gif = format == "gif";
    const auto target = outputFile(settings, true, gif ? "gif" : "mp4");
    if (target.empty()) return notify("screen.error.folder", {}, true);
    auto part = target;
    part.replace_extension(L".mkv");
    const auto beside = [&](std::wstring_view tail) { return target.parent_path() / (L".mt-" + target.stem().native() + std::wstring(tail)); };
    const auto packed = beside(L".tmp"), palette = beside(L".png");
    TempMarker packedMarker(packed), paletteMarker(palette);
    const auto forget = [&] {
        DeleteFileW(packed.c_str());
        DeleteFileW(palette.c_str());
        packedMarker.release();
        paletteMarker.release();
    };
    const auto theme = settings.theme();
    const auto& options = settings.root["screen"];
    Frame frame(theme, area);
    Bar bar(theme, area, true, true);
    bar.show(L"00:00");
    screen::Child child;
    const int rate = static_cast<int>(std::clamp<std::int64_t>(options["fps"].asInt(30), 5, 60));
    std::string error;
    if (!child.start(ffmpeg, screen::recordArguments({area, rate, options["recordCursor"].asBool(true)}, part), &error)) {
        logEvent("screen.error.record", GetLastError());
        forget();
        DeleteFileW(part.c_str());
        return notify("screen.error.record", {}, true);
    }
    const auto started = GetTickCount64();
    bool cancelled = false;
    for (;;) {
        const HANDLE waits[]{stop.get(), child.handle()};
        const auto state = MsgWaitForMultipleObjects(2, waits, FALSE, 200, QS_ALLINPUT);
        if (!pump() || bar.choice() == Bar::Choice::Cancel) cancelled = true;
        const auto seconds = (GetTickCount64() - started) / 1000;
        bar.show(seconds >= 3600 ? std::format(L"{}:{:02}:{:02}", seconds / 3600, seconds / 60 % 60, seconds % 60) : std::format(L"{:02}:{:02}", seconds / 60, seconds % 60));
        if (cancelled || state == WAIT_OBJECT_0 || state == WAIT_OBJECT_0 + 1 || bar.choice() == Bar::Choice::Stop) break;
    }
    const auto throwAway = [&](bool keep) {
        forget();
        if (!keep || !recycle(part)) DeleteFileW(part.c_str());
    };
    if (cancelled) {
        child.kill();
        return throwAway(GetTickCount64() - started > 10'000);
    }
    stop.reset();
    ShowWindow(frame.handle(), SW_HIDE);
    bar.show(label("screen.saving"));
    child.finish();
    const auto settle = [&](screen::Child& process, ULONGLONG limit) {
        const auto end = GetTickCount64() + limit;
        while (process.running() && GetTickCount64() < end) {
            const HANDLE handle = process.handle();
            MsgWaitForMultipleObjects(1, &handle, FALSE, 200, QS_ALLINPUT);
            pump();
            if (bar.choice() == Bar::Choice::Cancel) return false;
        }
        return !process.running() && process.exitCode() == 0;
    };
    const bool whole = settle(child, 120'000);
    child.kill();
    const auto run = [&](const std::vector<std::wstring>& arguments) {
        screen::Child process;
        const bool good = process.start(ffmpeg, arguments) && settle(process, 3'600'000);
        process.kill();
        return good;
    };
    std::error_code ignored;
    const bool any = std::filesystem::exists(part, ignored) && std::filesystem::file_size(part, ignored) > 1000;
    bool good = any && bar.choice() != Bar::Choice::Cancel &&
        (gif ? run(screen::paletteArguments(part, palette)) && run(screen::gifArguments(part, palette, packed)) : run(screen::packArguments(part, packed)));
    if (bar.choice() == Bar::Choice::Cancel) return throwAway(true);
    for (int attempt = 0; good; ++attempt) {
        if (MoveFileExW(packed.c_str(), target.c_str(), MOVEFILE_WRITE_THROUGH)) break;
        if (attempt < 10) pumpFor(300);
        else good = false;
    }
    ShowWindow(bar.handle(), SW_HIDE);
    if (!good) logEvent("screen.error.record", GetLastError());
    forget();
    if (good) DeleteFileW(part.c_str());
    if (good && whole) return notify("screen.saved", target.native());
    if (good || any) return notify("screen.saved_broken", (good ? target : part).native(), true);
    DeleteFileW(part.c_str());
    notify("screen.error.record", {}, true);
}

}
