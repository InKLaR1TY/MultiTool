#include "install.h"

#include "digest.h"
#include "exchange.h"
#include "fetch.h"
#include "home.h"
#include "programs.h"
#include "shared/i18n.h"
#include "shared/ipc.h"
#include "shared/paths.h"
#include "shared/settings.h"
#include "shared/strings.h"
#include "shellmenu/modern.h"
#include "shellmenu/shellmenu.h"

#include <windows.h>
#include <shlobj.h>

#include <algorithm>
#include <mutex>

namespace mt::setup {
namespace {

constexpr std::string_view stateName = "modules.json", listName = "setup/installed.json", cacheName = "setup/files.zip", portableName = "portable.flag";

std::string shown(const std::filesystem::path& path) { return wideToUtf8(path.native()).value_or(""); }

void writeStaged(const Exchange& exchange, std::string_view name, std::string_view text) {
    std::string error;
    if (!writeFileAtomic(exchange.staged(name), text, &error)) throw Failure{"setup.error.write", error};
}

bool intact(const std::filesystem::path& place, const PackedFile& file) {
    std::error_code error;
    const auto actual = std::filesystem::file_size(place, error);
    return !error && actual == file.size && fileDigest(place) == file.sha256;
}

bool sameSize(const std::filesystem::path& file, std::uint64_t size) {
    std::error_code error;
    const auto actual = std::filesystem::file_size(file, error);
    return !error && actual == size;
}

Report failed(const Failure& failure) {
    Report report;
    report.cancelled = failure.cancelled;
    report.errorKey = failure.key;
    report.errorDetail = failure.detail;
    return report;
}

template<class Work>
Report guarded(Work work) {
    try {
        return work();
    } catch (const Failure& failure) {
        return failed(failure);
    } catch (const std::exception& failure) {
        return failed({"setup.error.unexpected", failure.what()});
    }
}

class Meter {
public:
    Meter(const Watch& watch) : watch_(watch) {}
    void begin(Stage stage, std::uint64_t total = 0) {
        step_ = {stage, 0, total};
        if (watch_) watch_(step_);
    }
    void add(std::uint64_t bytes) {
        step_.done += bytes;
        if (watch_) watch_(step_);
    }

private:
    const Watch& watch_;
    Step step_;
};

class DataPlace {
public:
    explicit DataPlace(const std::filesystem::path& folder) {
        const auto size = GetEnvironmentVariableW(variable, nullptr, 0);
        if (size) {
            previous_.resize(size);
            previous_.resize(GetEnvironmentVariableW(variable, previous_.data(), size));
        }
        SetEnvironmentVariableW(variable, folder.c_str());
    }
    ~DataPlace() { SetEnvironmentVariableW(variable, previous_.empty() ? nullptr : previous_.c_str()); }
    DataPlace(const DataPlace&) = delete;
    DataPlace& operator=(const DataPlace&) = delete;

private:
    static constexpr wchar_t variable[] = L"MULTITOOL_DATA_DIR";
    std::wstring previous_;
};

void integrate(const Plan& plan, const std::string& version, std::uint64_t bytes, bool fresh) {
    std::optional<DataPlace> place;
    if (plan.portable) place.emplace(plan.folder);
    std::error_code missing;
    const bool savedLanguage = std::filesystem::exists(dataDir() / L"settings.json", missing);
    auto settings = Settings::load();
    const auto root = static_cast<const Json&>(settings.root);
    const bool menu = plan.shellMenu.value_or(root["shellMenu"].asBool());
    const auto language = plan.language.empty() ? (fresh && !savedLanguage ? std::string("system") : root["language"].asString()) : plan.language;
    std::string error;
    if (plan.autostart || plan.shellMenu || !plan.language.empty() || fresh) {
        const bool saved = settings.update([&](Json& target) {
            if (plan.autostart) target["autostart"] = *plan.autostart;
            target["shellMenu"] = menu;
            target["language"] = language;
        }, &error);
        if (!saved) throw Failure{"setup.error.settings", error};
    }
    if (plan.portable) return;
    HKEY classes = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\Classes", 0, nullptr, 0, KEY_READ | KEY_WRITE, nullptr, &classes, nullptr) == ERROR_SUCCESS) {
        const auto program = plan.folder / L"mt-shell.exe";
        if (menu) installShellMenu(classes, program, language);
        else if (plan.shellMenu) removeShellMenu(classes);
        HKEY software = nullptr;
        if (modernMenuInstalled() && RegOpenKeyExW(HKEY_CURRENT_USER, L"Software", 0, KEY_READ | KEY_WRITE, &software) == ERROR_SUCCESS) {
            writeModernItems(software, program, language);
            RegCloseKey(software);
        }
        RegCloseKey(classes);
        SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
    }
    if (!saveShortcut(plan.folder) || !registerProgram(plan.folder, version, bytes, uiLanguage(language) == "en")) throw Failure{"setup.error.registry", "MultiTool"};
}

}

std::optional<ModuleCatalog> packageModules(const Package& package) {
    const auto text = package.read("assets/modules.json");
    const auto json = text ? parseJson(*text) : std::nullopt;
    return json ? readModules(*json) : std::nullopt;
}

std::optional<Installed> readInstalled(const std::filesystem::path& folder) {
    const auto text = readFile(folder / L"setup" / L"installed.json");
    const auto json = text ? parseJson(*text) : std::nullopt;
    auto files = json ? readFileList((*json)["files"]) : std::nullopt;
    if (!files) return std::nullopt;
    Installed installed{(*json)["version"].asString(), std::move(*files), utf8ToWide((*json)["source"].asString()).value_or(L""),
        (*json)["keepFiles"].asBool(true), (*json)["portable"].asBool(), {}};
    if (const auto state = readFile(folder / L"modules.json"))
        if (const auto parsed = parseJson(*state)) installed.modules = readModuleState(*parsed);
    return installed;
}

std::filesystem::path programFolder(const std::filesystem::path& chosen) {
    std::error_code error;
    const bool ours = std::filesystem::exists(chosen / L"mt-core.exe", error) || std::filesystem::exists(chosen / L"setup" / L"installed.json", error) ||
        std::filesystem::exists(chosen / portableName, error);
    if (ours || Exchange::unfinished(chosen) || !std::filesystem::exists(chosen, error) || std::filesystem::is_empty(chosen, error)) return chosen;
    return chosen / L"MultiTool";
}

std::string folderProblem(const std::filesystem::path& folder) {
    if (!folder.is_absolute() || !folder.has_relative_path() || !isLocalPath(folder.native())) return "setup.error.folder_local";
    wchar_t windows[MAX_PATH]{};
    if (GetWindowsDirectoryW(windows, MAX_PATH) && inside(windows, folder)) return "setup.error.folder_system";
    if (programFolder(folder) != folder) return "setup.error.folder_foreign";
    auto place = folder;
    std::error_code error;
    while (!std::filesystem::exists(place, error) && place.has_relative_path()) place = place.parent_path();
    const auto probe = place / (L"~mt" + std::to_wstring(GetCurrentProcessId()) + L".tmp");
    const WinHandle file(CreateFileW(probe.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_FLAG_DELETE_ON_CLOSE, nullptr));
    return file ? std::string() : "setup.error.folder_access";
}

std::vector<std::string> absentEngines(const ModuleCatalog& catalog, const ModuleSelection& selected,
    const std::vector<const Package*>& packages, const std::filesystem::path& folder) {
    std::vector<std::string> absent;
    for (const auto& id : neededEngines(catalog, selected)) {
        const auto prefix = "engines/" + id + "/";
        const bool packed = std::ranges::any_of(packages, [&](const Package* package) {
            const auto found = package->files().lower_bound(prefix);
            return found != package->files().end() && found->first.starts_with(prefix);
        });
        if (packed) continue;
        const auto* info = findEngineInfo(id);
        if (!info) continue;
        std::error_code error;
        if (std::filesystem::exists(enginePackFolder(*info, folder / L"engines") / info->file, error)) continue;
        if (findEngine(*info, EngineSearch{{}, {}, std::nullopt, true, false}).state == EngineState::Ready) continue;
        absent.push_back(id);
    }
    return absent;
}

Report install(const std::vector<const Package*>& packages, const Plan& plan, std::stop_token stop, const Watch& watch) {
    return guarded([&] {
        Report report;
        Meter meter(watch);
        meter.begin(Stage::Check);
        if (packages.empty()) throw Failure{"setup.error.package", {}};
        if (const auto problem = folderProblem(plan.folder); !problem.empty()) throw Failure{problem, shown(plan.folder)};
        if (!plan.portable) if (const auto problem = homeProblem(plan.home, plan.folder); !problem.empty()) throw Failure{problem, shown(plan.home)};
        const auto home = savedHome();
        const bool moving = !plan.portable && (!home || !samePath(*home, plan.home));
        if (moving) checkHome(plan.home);
        const auto catalog = packageModules(*packages.front());
        if (!catalog) throw Failure{"setup.error.package", "modules.json"};
        std::error_code error;
        const bool made = std::filesystem::create_directories(plan.folder, error);
        const auto before = [&] {
            Exchange::recover(plan.folder);
            return readInstalled(plan.folder);
        }();
        const bool fresh = !std::filesystem::exists(plan.folder / L"mt-core.exe", error);
        const auto& version = packages.front()->version();

        FileList result;
        std::vector<std::pair<std::string, const Package*>> unpack;
        std::vector<std::string> removed;
        std::uint64_t bytes = 0;
        for (const auto* package : packages) {
            if (package->version() != version) continue;
            for (const auto& [name, file] : package->files()) {
                if (result.contains(name) || !fileNeeded(*catalog, plan.selected, name)) continue;
                result[name] = file;
                const auto known = before ? before->files.find(name) : FileList::const_iterator{};
                if (before && known != before->files.end() && known->second == file && intact(under(plan.folder, name), file)) continue;
                unpack.emplace_back(name, package);
                bytes += file.size;
            }
        }
        if (before) {
            for (const auto& [name, file] : before->files) {
                if (result.contains(name)) continue;
                const bool engine = name.starts_with("engines/");
                if (fileNeeded(*catalog, plan.selected, name) && (engine || before->version == version) && sameSize(under(plan.folder, name), file.size)) result[name] = file;
                else removed.push_back(name);
            }
        } else {
            for (const auto* package : packages)
                for (const auto& [name, file] : package->files())
                    if (!result.contains(name) && std::filesystem::exists(under(plan.folder, name), error)) removed.push_back(name);
        }
        for (const auto& id : neededEngines(*catalog, plan.selected)) {
            const auto* info = findEngineInfo(id);
            const auto pack = info ? enginePackFolder(*info, plan.folder / L"engines") : std::filesystem::path();
            if (!info || !std::filesystem::exists(pack / info->file, error)) continue;
            for (const auto& entry : std::filesystem::recursive_directory_iterator(pack)) {
                if (!entry.is_regular_file()) continue;
                const auto name = wideToUtf8(entry.path().lexically_relative(plan.folder).generic_wstring()).value_or("");
                if (!result.contains(name) && safeName(name)) result[name] = {entry.file_size(), fileDigest(entry.path())};
            }
        }
        if (!result.contains("mt-core.exe")) throw Failure{"setup.error.package", "mt-core.exe"};

        std::vector<const EngineInfo*> downloads;
        std::uint64_t downloadBytes = 0;
        for (const auto& id : absentEngines(*catalog, plan.selected, packages, plan.folder)) {
            const auto size = engineDownloadSize(id, false);
            if (!plan.download || !size) {
                report.missingEngines.push_back(id);
                continue;
            }
            downloads.push_back(findEngineInfo(id));
            downloadBytes += size;
        }
        ULARGE_INTEGER space{};
        if (GetDiskFreeSpaceExW(plan.folder.c_str(), &space, nullptr, nullptr) && space.QuadPart < bytes * 2 + downloadBytes * 5 + (50ull << 20))
            throw Failure{"setup.error.space", shown(plan.folder)};

        Exchange exchange(plan.folder);
        std::vector<std::string> added;
        try {
            meter.begin(Stage::Unpack, bytes);
            for (const auto& [name, package] : unpack) {
                package->extract(name, exchange.staged(name), stop, [&](std::uint64_t count) { meter.add(count); });
                added.push_back(name);
            }
            if (!downloads.empty()) meter.begin(Stage::Download, downloadBytes);
            for (const auto* info : downloads) {
                const auto root = exchange.staged("engines");
                const auto folder = enginePackFolder(*info, root);
                auto unpacker = under(plan.folder, "engines") / L"none";
                if (const auto* seven = findEngineInfo("7zip-extra")) {
                    unpacker = enginePackFolder(*seven, root) / seven->file;
                    if (!std::filesystem::exists(unpacker, error)) unpacker = enginePackFolder(*seven, plan.folder / L"engines") / seven->file;
                }
                if (!std::filesystem::exists(unpacker, error)) unpacker.clear();
                fetchEngine(*info, folder, exchange.staged("setup").parent_path().parent_path() / L"loads", unpacker, stop, [&](std::uint64_t count) { meter.add(count); });
                for (const auto& entry : std::filesystem::recursive_directory_iterator(folder)) {
                    if (!entry.is_regular_file()) continue;
                    const auto name = shown(entry.path().lexically_relative(root.parent_path()).generic_wstring());
                    result[name] = {entry.file_size(), fileDigest(entry.path())};
                    added.push_back(name);
                }
            }
            writeStaged(exchange, stateName, dumpJson(moduleStateJson(*catalog, plan.selected), 1));
            added.emplace_back(stateName);
            const auto cache = under(plan.folder, cacheName);
            const bool fromCache = std::ranges::any_of(packages, [&](const Package* package) { return samePath(package->path(), cache); });
            if (plan.keepFiles && !fromCache) {
                packages.front()->copyTo(exchange.staged(cacheName), [](std::string_view name) { return !name.starts_with("engines/"); }, stop);
                added.emplace_back(cacheName);
            } else if (!plan.keepFiles && std::filesystem::exists(cache, error)) {
                removed.emplace_back(cacheName);
            }
            if (plan.portable) {
                writeStaged(exchange, portableName, "\n");
                added.emplace_back(portableName);
            } else if (std::filesystem::exists(under(plan.folder, portableName), error)) {
                removed.emplace_back(portableName);
            }
            const auto source = fromCache && before ? before->source : packages.front()->path();
            writeStaged(exchange, listName, dumpJson(Json::Object{{"version", version}, {"source", shown(source)}, {"keepFiles", plan.keepFiles},
                {"portable", plan.portable}, {"files", fileListJson(result)}}));
            added.emplace_back(listName);
        } catch (...) {
            exchange.discard();
            if (made) RemoveDirectoryW(plan.folder.c_str());
            throw;
        }
        if (stop.stop_requested()) {
            exchange.discard();
            throw Failure{{}, {}, true};
        }

        ModuleSelection touched;
        for (const auto& name : added) touched.insert(asciiLower(name));
        for (const auto& name : removed) touched.insert(asciiLower(name));
        const auto from = [&](std::string_view prefix) { const auto found = touched.lower_bound(prefix); return found != touched.end() && found->starts_with(prefix); };
        const bool shared = moving || touched.contains("mt-core.exe");
        const auto running = runningFrom(plan.folder);
        const bool wasRunning = std::ranges::any_of(running, [](const Running& item) { return equalsIgnoreCase(item.name, L"mt-core.exe"); });
        meter.begin(Stage::Stop);
        std::string busy;
        const auto affected = [&](const std::wstring& name) {
            const auto program = asciiLower(wideToUtf8(name).value_or(""));
            if (program == "mt-setup.exe") return false;
            return shared || touched.contains(program) || (program == "mt-tools.exe" && (from("modules/") || from("tools-ui/"))) ||
                (program == "mt-worker.exe" && from("engines/"));
        };
        const auto restore = [&] { if (shared && wasRunning) startCore(plan.folder); };
        if (!stopPrograms(plan.folder, affected, &busy)) {
            exchange.discard();
            restore();
            throw Failure{"setup.error.running", busy};
        }
        meter.begin(Stage::Replace, added.size() + removed.size());
        exchange.onStep = [&](std::size_t) { meter.add(1); };
        try {
            exchange.commit(added, removed);
        } catch (...) {
            restore();
            throw;
        }
        useAbsentModules([&] {
            ModuleSelection absent;
            for (const auto& entry : moduleStateJson(*catalog, plan.selected)["absent"].asArray()) absent.insert(entry.asString());
            return absent;
        }());
        report.added = added.size();
        report.removed = removed.size();
        try {
            if (moving) {
                meter.begin(Stage::Move);
                useHome(plan.home, stop, [&](std::uint64_t count) { meter.add(count); });
            }
            meter.begin(Stage::Finish);
            std::uint64_t total = 0;
            for (const auto& [name, file] : result) total += file.size;
            integrate(plan, version, total, fresh);
        } catch (...) {
            restore();
            throw;
        }
        if ((shared && wasRunning) || (plan.start && !wasRunning)) startCore(plan.folder);
        else if (wasRunning) pipeRequest("settings_changed");
        report.ok = true;
        return report;
    });
}

Report uninstall(const std::filesystem::path& folder, bool withHome, const Watch& watch) {
    return guarded([&] {
        Report report;
        Meter meter(watch);
        meter.begin(Stage::Check);
        Exchange::recover(folder);
        const auto installed = readInstalled(folder);
        if (!installed) throw Failure{"setup.error.not_installed", shown(folder)};
        meter.begin(Stage::Stop);
        std::string busy;
        if (!stopPrograms(folder, [](const std::wstring& name) { return !equalsIgnoreCase(name, L"mt-setup.exe"); }, &busy)) throw Failure{"setup.error.running", busy};
        std::vector<std::string> names{std::string(stateName), std::string(listName), std::string(cacheName)};
        for (const auto& [name, file] : installed->files) names.push_back(name);
        meter.begin(Stage::Replace, names.size());
        Exchange exchange(folder);
        exchange.onStep = [&](std::size_t) { meter.add(1); };
        exchange.commit({}, names);
        report.removed = names.size();
        meter.begin(Stage::Finish);
        const auto menu = modernMenuInstalled() ? modernMenuProgram() : std::filesystem::path{};
        const bool ownMenu = modernMenuInstalled() && (menu.empty() || equalsIgnoreCase(menu.parent_path().native(), folder.native()));
        const bool menuLeft = ownMenu && !changeModernMenu(false, nullptr);
        if (!installed->portable) {
            HKEY classes = nullptr;
            if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Classes", 0, KEY_READ | KEY_WRITE, &classes) == ERROR_SUCCESS) {
                if (shellMenuState(classes, folder / L"mt-shell.exe") != ShellMenuState::InstalledElsewhere) removeShellMenu(classes);
                RegCloseKey(classes);
                SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
            }
            removeAutostart(folder);
            removeShortcut(folder);
            unregisterProgram(folder);
            const auto home = savedHome();
            if (withHome && home) {
                if (const auto problem = homeProblem(*home, folder); !problem.empty()) throw Failure{problem, shown(*home)};
                if (!recycleHome(*home)) throw Failure{"setup.error.recycle", shown(*home)};
                RegDeleteTreeW(HKEY_CURRENT_USER, L"Software\\MultiTool");
            }
        }
        RemoveDirectoryW(folder.c_str());
        if (menuLeft) {
            report.errorKey = "setup.error.menu_left";
            return report;
        }
        report.ok = true;
        return report;
    });
}

Report moveHome(const std::filesystem::path& folder, const std::filesystem::path& home, std::stop_token stop, const Watch& watch) {
    return guarded([&] {
        Meter meter(watch);
        meter.begin(Stage::Check);
        if (std::filesystem::exists(folder / L"portable.flag")) throw Failure{"setup.error.portable", {}};
        if (const auto problem = homeProblem(home, folder); !problem.empty()) throw Failure{problem, shown(home)};
        checkHome(home);
        const auto running = runningFrom(folder);
        const bool wasRunning = std::ranges::any_of(running, [](const Running& item) { return equalsIgnoreCase(item.name, L"mt-core.exe"); });
        meter.begin(Stage::Stop);
        std::string busy;
        const bool stopped = stopPrograms(folder, [](const std::wstring& name) { return !equalsIgnoreCase(name, L"mt-setup.exe"); }, &busy);
        try {
            if (!stopped) throw Failure{"setup.error.running", busy};
            meter.begin(Stage::Move, treeSize(savedHome().value_or(defaultHome())));
            useHome(home, stop, [&](std::uint64_t count) { meter.add(count); });
        } catch (...) {
            if (wasRunning) startCore(folder);
            throw;
        }
        if (wasRunning) startCore(folder);
        Report report;
        report.ok = true;
        return report;
    });
}

Json reportJson(const Report& report) {
    Json::Array missing;
    for (const auto& id : report.missingEngines) missing.emplace_back(id);
    return Json::Object{{"ok", report.ok}, {"cancelled", report.cancelled}, {"error", report.errorKey}, {"detail", report.errorDetail},
        {"missingEngines", std::move(missing)}, {"added", report.added}, {"removed", report.removed}};
}

}
