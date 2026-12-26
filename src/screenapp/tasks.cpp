#include "tasks.h"

#include "bar.h"
#include "convert/engine.h"
#include "ocr/ocr.h"
#include "overlay.h"
#include "pin.h"
#include "screen/codes.h"
#include "screen/color.h"
#include "shared/ipc.h"
#include "shared/log.h"
#include "shared/paths.h"
#include "shared/strings.h"

#include <dwmapi.h>
#include <shlobj.h>

#include <array>
#include <format>

namespace mt::screenapp {
namespace {

using screen::Mode;
using screen::Outcome;

std::string imageFormat(const Settings& settings) {
    const auto& value = settings.root["screen"]["format"].asString();
    return value == "jpg" ? value : "png";
}

bool copyText(HWND owner, const std::string& text) {
    const auto value = wide(text);
    const auto memory = GlobalAlloc(GMEM_MOVEABLE, (value.size() + 1) * sizeof(wchar_t));
    if (!memory) return false;
    if (auto* target = static_cast<wchar_t*>(GlobalLock(memory))) {
        std::copy_n(value.c_str(), value.size() + 1, target);
        GlobalUnlock(memory);
    }
    for (int attempt = 0; attempt < 20; ++attempt, Sleep(25)) {
        if (!OpenClipboard(owner)) continue;
        const bool stored = EmptyClipboard() && SetClipboardData(CF_UNICODETEXT, memory);
        CloseClipboard();
        if (stored) return true;
        break;
    }
    GlobalFree(memory);
    return false;
}

bool saveNow(const Settings& settings, const screen::Image& image) {
    const auto file = outputFile(settings, false, imageFormat(settings));
    std::string error;
    const bool saved = !file.empty() && screen::save(image, file, &error);
    if (saved) notify("screen.saved", file.native());
    else notify(file.empty() ? "screen.error.folder" : "screen.error.save", {}, true);
    return saved;
}

bool saveAs(const Settings& settings, HWND owner, const screen::Image& image) {
    Microsoft::WRL::ComPtr<IFileSaveDialog> dialog;
    if (FAILED(CoCreateInstance(CLSID_FileSaveDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog)))) return false;
    constexpr COMDLG_FILTERSPEC types[]{{L"PNG", L"*.png"}, {L"JPEG", L"*.jpg;*.jpeg"}, {L"BMP", L"*.bmp"}, {L"TIFF", L"*.tif;*.tiff"}};
    dialog->SetFileTypes(4, types);
    const bool jpeg = imageFormat(settings) == "jpg";
    dialog->SetFileTypeIndex(jpeg ? 2 : 1);
    dialog->SetDefaultExtension(jpeg ? L"jpg" : L"png");
    if (const auto file = outputFile(settings, false, imageFormat(settings)); !file.empty()) {
        dialog->SetFileName(file.filename().c_str());
        Microsoft::WRL::ComPtr<IShellItem> folder;
        if (SUCCEEDED(SHCreateItemFromParsingName(file.parent_path().c_str(), nullptr, IID_PPV_ARGS(&folder)))) dialog->SetDefaultFolder(folder.Get());
    }
    if (FAILED(dialog->Show(owner))) return false;
    Microsoft::WRL::ComPtr<IShellItem> item;
    PWSTR path = nullptr;
    if (FAILED(dialog->GetResult(&item)) || FAILED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) return false;
    std::filesystem::path file = path;
    CoTaskMemFree(path);
    const auto extension = asciiLower(wideToUtf8(file.extension().native()).value_or(""));
    constexpr std::array<std::string_view, 6> known{".png", ".jpg", ".jpeg", ".bmp", ".tif", ".tiff"};
    if (std::ranges::find(known, extension) == known.end()) file = screen::freeName(file.parent_path(), file.filename().native(), L".png");
    if (screen::save(image, file)) return true;
    MessageBoxW(owner, label("screen.error.save").c_str(), L"MultiTool", MB_OK | MB_ICONWARNING);
    return false;
}

void readText(const Settings& settings, RECT place, const screen::Image& image) {
    Bar bar(settings.theme(), place, false, false);
    bar.show(label("screen.reading"));
    ocr::Result result;
    result.errorKey = "error.ocr.recognition_failed";
    inBackground([&] {
        const auto bytes = screen::encode(image, "png");
        result = ocr::recognize(bytes, {ocr::readableLanguage()});
    });
    ShowWindow(bar.handle(), SW_HIDE);
    if (!result.errorKey.empty()) return notify(result.errorKey, {}, true);
    if (result.text.find_first_not_of(" \r\n\t") == std::string::npos) return notify("screen.error.no_text", {}, true);
    if (!copyText(bar.handle(), result.text)) return notify("screen.error.clipboard", {}, true);
    notify("screen.copied_text", std::to_wstring(wide(result.text).size()));
}

void readCode(const Settings& settings, RECT place, const screen::Image& image) {
    Bar bar(settings.theme(), place, false, false);
    bar.show(label("screen.reading"));
    std::vector<screen::Code> codes;
    inBackground([&] { codes = screen::readCodes(image); });
    ShowWindow(bar.handle(), SW_HIDE);
    if (codes.empty()) return notify("screen.error.no_code", {}, true);
    std::string text;
    for (const auto& code : codes) text += (text.empty() ? "" : "\r\n") + code.text;
    if (!copyText(bar.handle(), text)) return notify("screen.error.clipboard", {}, true);
    auto shown = wide(text);
    if (shown.size() > 120) shown = shown.substr(0, 120) + L"…";
    notify("screen.copied_code", shown);
}

bool countdown(const Settings& settings, int seconds) {
    POINT cursor{};
    GetCursorPos(&cursor);
    auto area = screen::monitorArea(cursor);
    area.bottom = area.top;
    Bar bar(settings.theme(), area, true, false);
    static_cast<void>(GetAsyncKeyState(VK_ESCAPE));
    for (; seconds > 0; --seconds) {
        bar.show(label("screen.countdown", std::to_wstring(seconds)));
        for (int part = 0; part < 20 && bar.choice() == Bar::Choice::None; ++part) {
            pumpFor(50);
            if (GetAsyncKeyState(VK_ESCAPE) & 0x8001) return false;
        }
        if (bar.choice() == Bar::Choice::Cancel) return false;
        if (bar.choice() == Bar::Choice::Stop) break;
    }
    return true;
}

BOOL CALLBACK addMonitor(HMONITOR, HDC, LPRECT area, LPARAM data) {
    auto& monitors = *reinterpret_cast<std::vector<screen::Monitor>*>(data);
    monitors.push_back({*area, screen::monitorScale({(area->left + area->right) / 2, (area->top + area->bottom) / 2})});
    return TRUE;
}

RECT shifted(RECT area, LONG x, LONG y) {
    OffsetRect(&area, x, y);
    return area;
}

}

std::filesystem::path ffmpegPath(const Settings& settings) {
    return findFfmpeg(wide(settings.root["engines"]["ffmpeg"].asString()));
}

std::filesystem::path outputFile(const Settings& settings, bool video, std::string_view extension) {
    std::filesystem::path folder = wide(settings.root["screen"][video ? "recordFolder" : "folder"].asString());
    if (folder.empty()) folder = mediaDir(video);
    std::error_code error;
    std::filesystem::create_directories(folder, error);
    if (!folder.is_absolute() || !std::filesystem::is_directory(folder, error)) return {};
    SYSTEMTIME now{};
    GetLocalTime(&now);
    const auto stem = std::format(L"{} {:04}-{:02}-{:02} {:02}-{:02}-{:02}", label(video ? "screen.file.record" : "screen.file.shot"),
        now.wYear, now.wMonth, now.wDay, now.wHour, now.wMinute, now.wSecond);
    return screen::freeName(folder, stem, L"." + wide(extension));
}

int perform(const Settings& settings, const Job& job) {
    const auto mode = screen::modeOf(job.action);
    if (!mode) return 2;
    if (*mode == Mode::Record && stopRecording()) return 0;
    const WinHandle single(CreateMutexW(nullptr, FALSE, L"Local\\MultiTool.Screen.Overlay"));
    if (!single || WaitForSingleObject(single.get(), 0) == WAIT_TIMEOUT) return 0;
    if (job.after) {
        const WinHandle parent(OpenProcess(SYNCHRONIZE, FALSE, job.after));
        if (parent) WaitForSingleObject(parent.get(), 1500);
        DwmFlush();
    }
    std::filesystem::path ffmpeg;
    if (*mode == Mode::Record) {
        ffmpeg = ffmpegPath(settings);
        if (ffmpeg.empty()) {
            notify("screen.error.ffmpeg", {}, true);
            return 1;
        }
    }
    if (job.delay > 0 && !countdown(settings, job.delay)) return 0;
    const auto& options = settings.root["screen"];
    const RECT desktop = screen::desktopArea();
    auto shot = screen::capture(desktop, options["cursor"].asBool(false));
    if (shot.empty()) {
        notify("screen.error.capture", {}, true);
        return 1;
    }
    auto targets = screen::visibleWindows(desktop);
    if (*mode == Mode::Window) std::erase_if(targets, [](const screen::Target& target) { return GetAncestor(target.window, GA_ROOT) != target.window; });
    for (auto& target : targets) target.area = shifted(target.area, -desktop.left, -desktop.top);
    std::vector<screen::Monitor> monitors;
    EnumDisplayMonitors(nullptr, nullptr, addMonitor, reinterpret_cast<LPARAM>(&monitors));
    for (auto& monitor : monitors) monitor.area = shifted(monitor.area, -desktop.left, -desktop.top);
    POINT pointer{};
    GetCursorPos(&pointer);
    pointer = {pointer.x - desktop.left, pointer.y - desktop.top};
    auto colorFormat = options["colorFormat"].asString();
    if (std::ranges::find(screen::colorFormats, colorFormat) == screen::colorFormats.end()) colorFormat = "hex";
    screen::View view(std::move(shot), std::move(targets), std::move(monitors), {*mode, settings.theme(), colorFormat, pointer});
    auto overlay = std::make_unique<Overlay>(view, desktop);
    for (;;) {
        const auto outcome = overlay->run();
        if (outcome == Outcome::Cancel) return 0;
        if (outcome == Outcome::SaveAs) {
            if (saveAs(settings, overlay->handle(), view.picture())) return 0;
            continue;
        }
        if (outcome == Outcome::Copy) {
            if (screen::copyToClipboard(overlay->handle(), view.picture())) return 0;
            overlay->hide();
            notify("screen.error.clipboard", {}, true);
            continue;
        }
        if (outcome == Outcome::Save) {
            const auto image = view.picture();
            overlay->hide();
            if (saveNow(settings, image)) return 0;
            continue;
        }
        const RECT place = shifted(view.selection(), desktop.left, desktop.top);
        const auto image = outcome == Outcome::Color || outcome == Outcome::Measure || outcome == Outcome::Record || outcome == Outcome::Scroll ?
            screen::Image() : view.picture();
        const auto text = view.text();
        if (outcome == Outcome::Color || outcome == Outcome::Measure) {
            const bool copied = copyText(overlay->handle(), text);
            overlay.reset();
            if (copied) notify("screen.copied_value", wide(text));
            else notify("screen.error.clipboard", {}, true);
            return copied ? 0 : 1;
        }
        overlay.reset();
        DwmFlush();
        ReleaseMutex(single.get());
        if (outcome == Outcome::Text) readText(settings, place, image);
        else if (outcome == Outcome::Code) readCode(settings, place, image);
        else if (outcome == Outcome::Scroll) scrollCapture(settings, place);
        else if (outcome == Outcome::Record) record(settings, place, job.format, ffmpeg);
        else if (outcome == Outcome::Pin) Pin(settings.theme(), image, {place.left, place.top},
            [&](HWND, const screen::Image& picture) { saveNow(settings, picture); }).run();
        return 0;
    }
}

}
