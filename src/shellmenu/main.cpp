#include "cli/cli.h"
#include "convert/convert.h"
#include "modern.h"
#include "shellmenu.h"
#include "shared/i18n.h"
#include "shared/paths.h"
#include "shared/process_launch.h"
#include "shared/settings.h"
#include "shared/strings.h"

#include <memory>
#include <shellapi.h>

namespace {

using namespace mt;

void showMessage(std::string_view text, std::string_view title, UINT icon) {
    const auto body = utf8ToWide(text).value_or(L"");
    const auto caption = utf8ToWide(tr(title)).value_or(L"");
    MessageBoxW(nullptr, body.c_str(), caption.c_str(), MB_OK | icon | MB_SETFOREGROUND);
}

void runVerb(const ShellVerb& verb, std::vector<std::wstring> files, const StartProcess& start) {
    ActionResult action;
    try {
        ActionContext context{ContextKind::Files, {}, std::move(files)};
        if (verb.format) {
            action = queueConversion(context, Json::Object{{"to", verb.format}}, localDataDir(), start,
                Completion::Started);
        } else if (std::wstring_view(verb.id) == L"04.all_actions") {
            const auto settings = Settings::load();
            const auto& style = settings.root["menu"]["styleClick"].asString();
            POINT cursor{};
            GetCursorPos(&cursor);
            action = openFileMenu(context, style == "list" ? L"list" : style == "grid" ? L"grid" : L"radial",
                cursor, GetForegroundWindow(), localDataDir(), start);
        } else {
            ActionRegistry actions;
            registerFileActions(actions);
            const bool copy = std::wstring_view(verb.id) == L"02.copy_path";
            action = actions.run(copy ? "file.copy_path" : "file.hash", context, Json::Object{});
            if (action.ok && copy && !copyTextToClipboard(action.text)) action = {false, {}, "shell.error.clipboard", {}};
            if (action.ok && !copy) showMessage(action.text, verb.titleKey, MB_ICONINFORMATION);
        }
    } catch (const std::exception&) {
        action = {false, {}, "cli.error.failure", {}};
    }
    if (!action.ok) {
        auto message = tr(action.errorKey);
        if (!action.errorDetail.empty()) message += "\n" + action.errorDetail;
        showMessage(message, "menu.tray", MB_ICONERROR);
    }
}

int serveVerb(const ShellVerb& verb, REFCLSID clsid, const StartProcess& start) {
    const auto result = serveDropTarget(clsid, [&](std::vector<std::wstring> files) { runVerb(verb, std::move(files), start); });
    if (FAILED(result)) {
        showMessage(tr("shell.error.server") + " (" + std::to_string(result) + ")", "menu.tray", MB_ICONERROR);
        return 1;
    }
    return 0;
}

std::vector<std::wstring> givenFiles() {
    constexpr std::size_t limit = 64 << 20;
    const auto input = GetStdHandle(STD_INPUT_HANDLE);
    std::string bytes;
    char part[16384];
    for (DWORD count = 0; bytes.size() < limit && ReadFile(input, part, sizeof(part), &count, nullptr) && count;) bytes.append(part, count);
    std::wstring text(bytes.size() / sizeof(wchar_t), L'\0');
    memcpy(text.data(), bytes.data(), text.size() * sizeof(wchar_t));
    std::vector<std::wstring> files;
    for (std::size_t from = 0, to; (to = text.find(L'\0', from)) != text.npos; from = to + 1)
        if (to > from) files.push_back(text.substr(from, to - from));
    return files;
}

std::span<const std::byte> logo() {
    const auto place = FindResourceW(nullptr, MAKEINTRESOURCEW(1), RT_RCDATA);
    const auto data = place ? LoadResource(nullptr, place) : nullptr;
    return data ? std::span(static_cast<const std::byte*>(LockResource(data)), SizeofResource(nullptr, place)) : std::span<const std::byte>{};
}

}

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    using namespace mt;
    int count = 0;
    const std::unique_ptr<wchar_t*, decltype(&LocalFree)> arguments(CommandLineToArgvW(GetCommandLineW(), &count), LocalFree);
    if (!arguments || count < 3 || count > 5) return 2;
    const std::vector<std::wstring_view> args(arguments.get() + 1, arguments.get() + count);
    if (count == 3 && args[0] == L"--modern-menu") return installModernPackage(args[1], logo());
    const bool files = count == 3 && args[0] == L"--files";
    if (!files && (count == 3 || args[0] != L"--drop-target" ||
        (!equalsIgnoreCase(args[2], L"-Embedding") && !equalsIgnoreCase(args[2], L"/Embedding")))) return 2;
    CLSID other{};
    if (count == 5 && FAILED(CLSIDFromString(arguments.get()[4], &other))) return 2;
    try {
        SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        setLanguage(Settings::load().root["language"].asString());
        const StartProcess start = [](std::wstring_view executable, const auto& parameters, std::string& error) {
            return static_cast<bool>(launchProcess(executableDir() / executable, parameters, &error, {}, CREATE_NO_WINDOW));
        };
        for (const auto& verb : shellVerbs()) {
            if (args[1] != verb.id) continue;
            if (!files) return serveVerb(verb, count == 5 ? other : verb.clsid, start);
            runVerb(verb, givenFiles(), start);
            return 0;
        }
        return 2;
    } catch (const std::exception&) {
        showMessage(tr("shell.error.server"), "menu.tray", MB_ICONERROR);
        return 1;
    }
}
