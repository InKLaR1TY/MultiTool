#include "window.h"

#include "exchange.h"
#include "engine_access.h"
#include "fetch.h"
#include "programs.h"
#include "shared/i18n.h"
#include "shared/paths.h"
#include "shared/process_launch.h"
#include "shared/settings.h"
#include "shared/strings.h"
#include "shared/win_handle.h"

#include <objbase.h>
#include <shellapi.h>

#include <algorithm>
#include <map>
#include <memory>

namespace {

using namespace mt;
using namespace mt::setup;

struct Arguments {
    std::map<std::wstring, std::wstring, std::less<>> values;
    bool has(std::wstring_view name) const { return values.contains(name); }
    std::wstring value(std::wstring_view name) const {
        const auto found = values.find(name);
        return found == values.end() ? std::wstring() : found->second;
    }
};

std::optional<Arguments> parse() {
    static constexpr std::wstring_view flags[]{L"--quiet", L"--all", L"--light", L"--update", L"--uninstall", L"--with-home", L"--portable", L"--download",
        L"--no-start", L"--drop-files", L"--copied"};
    static constexpr std::wstring_view named[]{L"--folder", L"--home", L"--select", L"--selection", L"--move-home", L"--report", L"--autostart", L"--shell-menu",
        L"--language", L"--package", L"--pack", L"--output", L"--fetch-engine", L"--remove-engine"};
    static constexpr std::wstring_view places[]{L"--folder", L"--home", L"--selection", L"--move-home", L"--report", L"--package", L"--pack", L"--output"};
    int count = 0;
    const std::unique_ptr<wchar_t*, decltype(&LocalFree)> list(CommandLineToArgvW(GetCommandLineW(), &count), LocalFree);
    if (!list) return std::nullopt;
    Arguments result;
    for (int i = 1; i < count; ++i) {
        const std::wstring name = list.get()[i];
        if (std::ranges::find(flags, name) != std::end(flags)) result.values[name];
        else if (std::ranges::find(named, name) != std::end(named) && i + 1 < count) {
            std::wstring value = list.get()[++i];
            std::error_code error;
            if (std::ranges::find(places, name) != std::end(places) && !value.empty()) value = std::filesystem::absolute(value, error).native();
            if (error) return std::nullopt;
            result.values[name] = std::move(value);
        }
        else return std::nullopt;
    }
    return result;
}

void print(const Json& line) {
    const HANDLE output = GetStdHandle(STD_OUTPUT_HANDLE);
    if (!output || output == INVALID_HANDLE_VALUE) return;
    const auto text = dumpJson(line) + "\n";
    DWORD written = 0;
    WriteFile(output, text.data(), static_cast<DWORD>(text.size()), &written, nullptr);
}

Watch printer() {
    return [last = std::pair{-1, -1}](const Step& step) mutable {
        static constexpr const char* names[]{"check", "unpack", "download", "stop", "replace", "move", "finish"};
        const std::pair now{static_cast<int>(step.stage), step.total ? static_cast<int>(step.done * 100 / step.total) : 0};
        if (now == last) return;
        last = now;
        print(Json::Object{{"stage", names[now.first]}, {"percent", std::min(now.second, 100)}});
    };
}

std::optional<bool> toggle(const Arguments& arguments, std::wstring_view name) {
    if (!arguments.has(name)) return std::nullopt;
    const auto value = arguments.value(name);
    if (value != L"on" && value != L"off") throw Failure{"setup.error.arguments", wideToUtf8(name).value_or("")};
    return value == L"on";
}

Report optionalChange(const ModuleCatalog& catalog, const Arguments& arguments) {
    const bool remove = arguments.has(L"--remove-engine");
    const auto id = wideToUtf8(arguments.value(remove ? L"--remove-engine" : L"--fetch-engine")).value_or("");
    const auto* info = optionalEngine(id, catalog);
    if (!info || (remove && arguments.has(L"--fetch-engine"))) throw Failure{"setup.error.engine", {}};
    const auto root = enginePackRoot();
    const auto target = enginePackFolder(*info, root);
    std::error_code error;
    Report report;
    if (remove) {
        report.removed = std::filesystem::remove_all(target, error) ? 1 : 0;
        if (error) throw Failure{"setup.error.write", info->name};
    } else if (findEngine(id).state != EngineState::Ready) {
        const std::filesystem::path reportPath = arguments.value(L"--report");
        const auto work = reportPath.parent_path();
        const bool callerWork = work.parent_path() == root && work.filename().native().starts_with(L".mt-fetch-{") &&
            std::filesystem::is_directory(work, error);
        if (!std::filesystem::create_directories(root, error) && error) throw Failure{"setup.error.write", info->name};
        std::optional<Workspace> scratch;
        if (!callerWork) scratch.emplace(root);
        const auto unpacker = findEngine("7z");
        const auto total = engineDownloadSize(id, !unpacker.path.empty());
        auto notify = printer();
        std::uint64_t downloaded = 0;
        notify({Stage::Download, downloaded, total});
        if (std::filesystem::exists(target, error)) {
            std::filesystem::remove_all(target, error);
            if (error) throw Failure{"setup.error.write", info->name};
        }
        fetchEngine(*info, target, (callerWork ? work : scratch->path) / L"files", unpacker.path, {},
            [&](std::uint64_t count) { downloaded += count; notify({Stage::Download, downloaded, total}); });
        notify({Stage::Finish, total, total});
        report.added = 1;
    }
    report.ok = true;
    return report;
}

Report quietInstall(Session& session, const Arguments& arguments) {
    if (!session.main) throw Failure{"setup.error.no_package", {}};
    Plan plan;
    plan.folder = session.folder;
    plan.home = arguments.has(L"--home") ? std::filesystem::path(arguments.value(L"--home")) : session.home;
    plan.selected = session.selected;
    if (arguments.has(L"--all")) plan.selected = allModules(session.catalog);
    if (arguments.has(L"--light")) plan.selected = lightModules(session.catalog);
    auto names = arguments.has(L"--select") ? wideToUtf8(arguments.value(L"--select")) : std::nullopt;
    if (arguments.has(L"--selection")) {
        const auto text = readFile(arguments.value(L"--selection"));
        const auto json = text ? parseJson(*text) : std::nullopt;
        if (!json || !json->isArray()) throw Failure{"setup.error.arguments", "--selection"};
        names.emplace();
        for (const auto& id : json->asArray()) *names += (names->empty() ? "" : ",") + id.asString();
    }
    if (names) {
        const auto parsed = parseSelection(session.catalog, *names);
        if (!parsed) throw Failure{"setup.error.arguments", *names};
        plan.selected = *parsed;
    }
    if (plan.selected.empty()) throw Failure{"setup.error.empty", {}};
    plan.autostart = toggle(arguments, L"--autostart");
    plan.shellMenu = toggle(arguments, L"--shell-menu");
    plan.language = wideToUtf8(arguments.value(L"--language")).value_or("");
    if (!plan.language.empty() && plan.language != "system" && plan.language != "ru" && plan.language != "en") throw Failure{"setup.error.arguments", "--language"};
    plan.portable = arguments.has(L"--portable") || (session.installed && session.installed->portable);
    plan.keepFiles = !arguments.has(L"--drop-files") && (!session.installed || session.installed->keepFiles);
    plan.download = arguments.has(L"--download");
    plan.start = !arguments.has(L"--no-start");
    return install(session.packages(), plan, {}, printer());
}

bool relaunch(const std::filesystem::path& program, const std::filesystem::path& folder, const Arguments& arguments) {
    const auto place = std::filesystem::temp_directory_path() / (L"MultiTool-remove-" + std::to_wstring(GetTickCount64()));
    std::error_code error;
    std::filesystem::create_directories(place, error);
    const auto copy = place / L"mt-setup.exe";
    if (!CopyFileW(program.c_str(), copy.c_str(), TRUE)) return false;
    std::wstring command = quoteArgument(copy.native()) + L" --uninstall --copied --folder " + quoteArgument(folder.native());
    for (const auto* flag : {L"--quiet", L"--with-home"}) if (arguments.has(flag)) command += std::wstring(L" ") + flag;
    if (arguments.has(L"--report")) command += L" --report " + quoteArgument(arguments.value(L"--report"));
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    if (!CreateProcessW(copy.c_str(), command.data(), nullptr, nullptr, FALSE, 0, nullptr, place.c_str(), &startup, &process)) return false;
    AllowSetForegroundWindow(process.dwProcessId);
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    return true;
}

int finish(const Report& report, const Arguments& arguments) {
    print(Json::Object{{"report", reportJson(report)}});
    if (arguments.has(L"--report")) writeFileAtomic(arguments.value(L"--report"), dumpJson(reportJson(report), 2) + '\n');
    return report.ok ? 0 : 1;
}

std::filesystem::path executablePath() {
    std::wstring value(32768, L'\0');
    value.resize(GetModuleFileNameW(nullptr, value.data(), static_cast<DWORD>(value.size())));
    return value;
}

int start() {
    const auto arguments = parse();
    if (!arguments) return 2;
    const bool quiet = arguments->has(L"--quiet");
    const auto program = executablePath();
    Report report;
    std::optional<Workspace> workspace;
    try {
        if (arguments->has(L"--pack")) {
            buildPackage(program, arguments->value(L"--pack"), MT_VERSION, arguments->value(L"--output"));
            return 0;
        }
        workspace.emplace();
        const bool removal = arguments->has(L"--uninstall");
        auto mutex = std::wstring(L"Local\\MultiTool.Setup");
        if (ownDataPlace()) mutex += L"." + dataMark();
        const WinHandle single(CreateMutexW(nullptr, FALSE, mutex.c_str()));
        const auto turn = single ? WaitForSingleObject(single.get(), removal || quiet ? 15'000 : 0) : WAIT_FAILED;
        const bool alone = turn == WAIT_OBJECT_0 || turn == WAIT_ABANDONED;
        if (arguments->has(L"--fetch-engine") || arguments->has(L"--remove-engine")) {
            if (!quiet) throw Failure{"setup.error.arguments", {}};
            if (!alone) throw Failure{"setup.error.twice", {}};
            const auto parent = program.parent_path();
            const auto folder = parent.filename() == L"setup" ? parent.parent_path() : parent;
            auto catalog = loadModules(folder / L"assets");
            if (catalog) {
                useAssets(folder / L"assets");
            } else if (auto package = Package::open(program)) {
                catalog = packageModules(*package);
                Session packaged;
                packaged.main = std::move(*package);
                prepareAssets(packaged, workspace->path);
            }
            if (!catalog) throw Failure{"setup.error.no_package", {}};
            return finish(optionalChange(*catalog, *arguments), *arguments);
        }
        SetCurrentDirectoryW(workspace->path.c_str());
        auto session = openSession(program, arguments->value(L"--folder"), alone);
        if (arguments->has(L"--package")) {
            auto package = Package::open(arguments->value(L"--package"));
            if (!package) throw Failure{"setup.error.package", {}};
            usePackage(session, std::move(*package));
        }
        prepareAssets(session, workspace->path);
        const bool saved = std::filesystem::exists(dataDir() / L"settings.json");
        const auto settings = Settings::load();
        const Json& root = settings.root;
        setLanguage(saved ? root["language"].asString() : std::string("system"));
        if (removal && session.inside && !arguments->has(L"--copied")) {
            if (relaunch(program, session.folder, *arguments)) return 0;
            throw Failure{"setup.error.write", "mt-setup.exe"};
        }
        if (!alone) {
            if (const HWND shown = FindWindowW(L"MultiTool.Setup", nullptr); shown && !quiet) {
                SetForegroundWindow(shown);
                return 0;
            }
            throw Failure{"setup.error.twice", {}};
        }
        if (arguments->has(L"--move-home")) {
            const std::filesystem::path home = arguments->value(L"--move-home");
            return quiet ? finish(moveHome(session.folder, home, {}, printer()), *arguments) : showWindow(std::move(session), Mode::Move, home);
        }
        if (removal && !session.installed) throw Failure{"setup.error.not_installed", wideToUtf8(session.folder.native()).value_or("")};
        if (!quiet) return showWindow(std::move(session), removal ? Mode::Remove : Mode::Install);
        report = removal ? uninstall(session.folder, arguments->has(L"--with-home"), printer()) : quietInstall(session, *arguments);
    } catch (const Failure& failure) {
        report.errorKey = failure.key;
        report.errorDetail = failure.detail;
        report.cancelled = failure.cancelled;
    } catch (const std::exception& failure) {
        report.errorKey = "setup.error.unexpected";
        report.errorDetail = failure.what();
    }
    if (!quiet && !report.ok) {
        const auto text = tr(report.errorKey);
        const auto shown = text == report.errorKey || text.empty() ? "MultiTool: " + report.errorKey : text;
        MessageBoxW(nullptr, utf8ToWide(shown + (report.errorDetail.empty() ? "" : "\n" + report.errorDetail)).value_or(L"").c_str(), L"MultiTool", MB_OK | MB_ICONERROR | MB_SETFOREGROUND);
    }
    return finish(report, *arguments);
}

}

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_SYSTEM32);
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    const int result = start();
    if (SUCCEEDED(com)) CoUninitialize();
    return result;
}
