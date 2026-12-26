#include "operations.h"
#include "automation/automation.h"
#include "convert.h"
#include "i18n.h"
#include "ipc.h"
#include "modules.h"
#include "paths.h"
#include "strings.h"
#include "win_handle.h"

#include <shellapi.h>
#include <shobjidl.h>
#include <tlhelp32.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <set>
#include <thread>

#include "clip/store.h"
#include "engines/engines.h"
#include "shellmenu/modern.h"
#include "shellmenu/shellmenu.h"

namespace mt::studio {
namespace {

using Microsoft::WRL::ComPtr;
using Path = std::filesystem::path;
constexpr std::wstring_view menusName = L"menus.json";

Json fail(std::string_view key, std::string_view detail = {}) {
    return Json::Object{{"ok", false}, {"error", key}, {"detail", detail}};
}

Json success(Json data = Json::Object{}) {
    return Json::Object{{"ok", true}, {"data", std::move(data)}};
}

std::string utf8(std::wstring_view text) {
    return wideToUtf8(text).value_or("");
}

Json document(const Path& path) {
    std::string error;
    auto bytes = readFile(path, &error);
    if (!bytes) throw std::runtime_error(error);
    if (bytes->starts_with("\xEF\xBB\xBF")) bytes->erase(0, 3);
    const auto parsed = parseJson(*bytes, &error);
    if (!parsed || !parsed->isObject()) throw std::runtime_error(error.empty() ? "json.expected_object" : error);
    return *parsed;
}

Json defaults(std::wstring_view name) {
    return document(assetsDir() / L"defaults" / name);
}

constexpr auto runKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";

std::wstring coreCommand() {
    return L"\"" + (executableDir() / L"mt-core.exe").native() + L"\"";
}

bool autostart() {
    DWORD size = 0;
    if (RegGetValueW(HKEY_CURRENT_USER, runKey, L"MultiTool", RRF_RT_REG_SZ, nullptr, nullptr, &size) != ERROR_SUCCESS) return false;
    std::wstring value(size / sizeof(wchar_t), L'\0');
    if (RegGetValueW(HKEY_CURRENT_USER, runKey, L"MultiTool", RRF_RT_REG_SZ, nullptr, value.data(), &size) != ERROR_SUCCESS) return false;
    value.resize(wcsnlen(value.data(), value.size()));
    return equalsIgnoreCase(value, coreCommand());
}

bool setAutostart(bool enabled) {
    if (!enabled && !autostart()) return true;
    HKEY key = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, runKey, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &key, nullptr) != ERROR_SUCCESS) return false;
    const auto command = coreCommand();
    const auto result = enabled ? RegSetValueExW(key, L"MultiTool", 0, REG_SZ,
        reinterpret_cast<const BYTE*>(command.c_str()), static_cast<DWORD>((command.size() + 1) * sizeof(wchar_t))) :
        RegDeleteValueW(key, L"MultiTool");
    RegCloseKey(key);
    return result == ERROR_SUCCESS || (!enabled && result == ERROR_FILE_NOT_FOUND);
}

bool setShellMenu(bool enabled) {
    return enabled ? installShellMenu() : removeShellMenu();
}

Json processes() {
    Json::Array values;
    const WinHandle snapshot(CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0));
    PROCESSENTRY32W item{};
    item.dwSize = sizeof(item);
    std::set<std::string> found;
    if (snapshot && Process32FirstW(snapshot.get(), &item)) {
        do {
            const auto name = utf8(item.szExeFile);
            if (asciiLower(name).ends_with(".exe") && found.insert(asciiLower(name)).second) values.emplace_back(name);
        } while (Process32NextW(snapshot.get(), &item) && values.size() < 256);
    }
    std::ranges::sort(values, {}, [](const Json& value) { return asciiLower(value.asString()); });
    return values;
}

bool systemLight() {
    DWORD value = 0;
    DWORD size = sizeof(value);
    return RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
        L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &value, &size) == ERROR_SUCCESS && value != 0;
}

std::optional<Path> choose(HWND owner, bool save, bool folder, bool executable) {
    ComPtr<IFileDialog> dialog;
    const auto created = CoCreateInstance(save ? CLSID_FileSaveDialog : CLSID_FileOpenDialog, nullptr,
        CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog));
    if (FAILED(created)) throw std::runtime_error("IFileDialog (" + std::to_string(created) + ")");
    FILEOPENDIALOGOPTIONS options{};
    dialog->GetOptions(&options);
    dialog->SetOptions(options | FOS_FORCEFILESYSTEM | FOS_NOCHANGEDIR | (folder ? FOS_PICKFOLDERS : 0));
    if (!folder) {
        const COMDLG_FILTERSPEC type = executable ? COMDLG_FILTERSPEC{L"FFmpeg (ffmpeg.exe)", L"ffmpeg.exe"} :
            COMDLG_FILTERSPEC{L"JSON (*.json)", L"*.json"};
        dialog->SetFileTypes(1, &type);
        if (save) {
            dialog->SetDefaultExtension(L"json");
            dialog->SetFileName(L"multitool-settings.json");
        }
    }
    const auto shown = dialog->Show(owner);
    if (shown == HRESULT_FROM_WIN32(ERROR_CANCELLED)) return std::nullopt;
    if (FAILED(shown)) throw std::runtime_error("IFileDialog.Show (" + std::to_string(shown) + ")");
    ComPtr<IShellItem> item;
    PWSTR name = nullptr;
    if (FAILED(dialog->GetResult(&item)) || FAILED(item->GetDisplayName(SIGDN_FILESYSPATH, &name))) {
        throw std::runtime_error("IFileDialog.GetResult");
    }
    const std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> holder(name, CoTaskMemFree);
    return Path(name);
}

Json openTarget(const Path& path) {
    const auto result = ShellExecuteW(nullptr, L"open", path.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    return reinterpret_cast<INT_PTR>(result) > 32 ? success() : fail("studio.error.open");
}

Json clearLogs() {
    const auto folder = localDataDir() / L"logs";
    std::error_code error;
    const auto status = std::filesystem::symlink_status(folder, error);
    if (status.type() == std::filesystem::file_type::not_found) return success();
    if (error || !std::filesystem::is_directory(status) ||
        (GetFileAttributesW(folder.c_str()) & FILE_ATTRIBUTE_REPARSE_POINT)) return fail("studio.error.logs");
    for (const auto& entry : std::filesystem::directory_iterator(folder)) {
        if (entry.is_regular_file() && asciiLower(utf8(entry.path().extension().native())) == ".log" &&
            !(GetFileAttributesW(entry.path().c_str()) & FILE_ATTRIBUTE_REPARSE_POINT)) {
            std::filesystem::remove(entry.path(), error);
            if (error) return fail("studio.error.logs", std::to_string(error.value()));
        }
    }
    return success();
}

std::wstring diagnostics(const Operations& state) {
    DWORD build = 0;
    wchar_t buffer[32]{};
    DWORD size = sizeof(buffer);
    if (RegGetValueW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion",
        L"CurrentBuildNumber", RRF_RT_REG_SZ, nullptr, buffer, &size) == ERROR_SUCCESS) {
        build = wcstoul(buffer, nullptr, 10);
    }
    const auto& ffmpeg = state.engine;
    const auto engineState = ffmpeg["found"].asBool() ? tr("studio.engine.found") : tr("studio.engine.missing");
    return L"MultiTool " MT_VERSION L" x64\r\nWindows " + std::to_wstring(build) + L"\r\nDPI " +
        std::to_wstring(GetDpiForWindow(state.window)) + L"\r\nWebView2 " + state.browserVersion +
        L"\r\nWIC\r\nFFmpeg " + utf8ToWide(engineState + " " + ffmpeg["version"].asString()).value_or(L"");
}

bool copyDiagnostics(HWND window, std::wstring_view text) {
    const auto memory = GlobalAlloc(GMEM_MOVEABLE, (text.size() + 1) * sizeof(wchar_t));
    if (!memory) return false;
    auto* data = static_cast<wchar_t*>(GlobalLock(memory));
    if (!data) {
        GlobalFree(memory);
        return false;
    }
    std::ranges::copy(text, data);
    data[text.size()] = L'\0';
    GlobalUnlock(memory);
    const bool opened = OpenClipboard(window) != FALSE;
    const bool copied = opened && EmptyClipboard() && SetClipboardData(CF_UNICODETEXT, memory);
    if (opened) CloseClipboard();
    if (!copied) GlobalFree(memory);
    return copied;
}

Json testHotkey(const Json& payload, const Json& settings) {
    const auto& value = payload["key"].asString();
    if (value.empty()) return success();
    const auto keys = parseHotkey(value);
    const auto& bindings = settings["hotkeys"];
    for (const auto& [action, current] : bindings.asObject()) {
        if (action == payload["action"].asString() || current.asString().empty()) continue;
        if (current.asString() == value || (keys && keys == parseHotkey(current.asString()))) {
            return fail("studio.error.conflict", value);
        }
    }
    const auto& own = bindings[payload["action"].asString()].asString();
    if (!keys || own == value || parseHotkey(own) == keys) return success();
    if (!RegisterHotKey(nullptr, 0x4d54, keys->first | MOD_NOREPEAT, keys->second)) return fail("studio.error.conflict", value);
    UnregisterHotKey(nullptr, 0x4d54);
    return success();
}

bool backup(std::wstring_view name, std::wstring_view copy, std::string* error) {
    FileReadStatus status{};
    const auto bytes = readFile(dataDir() / name, error, &status);
    if (!bytes) return status == FileReadStatus::Missing;
    return writeFileAtomic(dataDir() / copy, *bytes, error);
}

bool restoreMenus(const std::optional<std::string>& bytes) {
    const auto path = dataDir() / menusName;
    if (bytes) return writeFileAtomic(path, *bytes);
    std::error_code error;
    std::filesystem::remove(path, error);
    return !error;
}

Json absentModules() {
    const auto bytes = readFile(moduleStateFile());
    const auto state = bytes ? parseJson(*bytes) : std::nullopt;
    const auto* absent = state ? state->find("absent") : nullptr;
    return absent && absent->isArray() ? *absent : Json(Json::Array{});
}

Json ownActions() {
    Json::Array list;
    ActionRegistry registry;
    registerUserActions(registry, loadAutomations());
    for (const auto* info : registry.all())
        list.push_back(Json::Object{{"id", info->id}, {"title", info->keywords.front()}, {"icon", info->icon},
            {"accepts", info->accepts == ContextKind::Files ? "files" : info->accepts == ContextKind::Text ? "text" : "none"}});
    return list;
}

Json shellState() {
    switch (shellMenuState()) {
    case ShellMenuState::Installed: return "installed";
    case ShellMenuState::InstalledElsewhere: return "elsewhere";
    case ShellMenuState::NotInstalled: break;
    }
    return "none";
}

}

Json probeEngine(const std::string& configured) {
    const auto executable = findFfmpeg(utf8ToWide(configured).value_or(L""));
    std::string version;
    if (!executable.empty()) {
        DWORD unused = 0;
        const auto size = GetFileVersionInfoSizeW(executable.c_str(), &unused);
        std::vector<BYTE> info(size);
        VS_FIXEDFILEINFO* fixed = nullptr;
        UINT length = 0;
        if (size && GetFileVersionInfoW(executable.c_str(), 0, size, info.data()) &&
            VerQueryValueW(info.data(), L"\\", reinterpret_cast<void**>(&fixed), &length) && length >= sizeof(*fixed)) {
            version = std::to_string(HIWORD(fixed->dwFileVersionMS)) + "." + std::to_string(LOWORD(fixed->dwFileVersionMS));
        }
    }
    return Json::Object{{"found", !executable.empty()}, {"version", version}, {"path", utf8(executable.native())}, {"pending", false}};
}

void Operations::useLanguage(const std::string& before) {
    const auto& language = static_cast<const Json&>(settings.root)["language"].asString();
    if (setLanguage(language); language == before) return;
    if (isShellMenuInstalled()) installShellMenu();
    if (modernMenuInstalled()) refreshModernMenu(language);
}

Outcome Operations::replaceAll(const Json& root, const Json& menus) {
    const auto oldMenus = readFile(dataDir() / menusName);
    const bool oldShell = isShellMenuInstalled(), oldAuto = autostart();
    const bool newShell = root["shellMenu"].asBool(), newAuto = root["autostart"].asBool();
    const auto restoreIntegrations = [&] {
        const bool shellOk = oldShell == newShell || setShellMenu(oldShell);
        const bool autoOk = oldAuto == newAuto || setAutostart(oldAuto);
        return shellOk && autoOk;
    };
    if (oldShell != newShell && !setShellMenu(newShell)) return {fail("studio.error.shell")};
    if (oldAuto != newAuto && !setAutostart(newAuto)) {
        return {fail(restoreIntegrations() ? "studio.error.autostart" : "studio.error.rollback")};
    }
    const auto oldLanguage = static_cast<const Json&>(settings.root)["language"].asString();
    std::string error;
    if (updateMenuFile([&](Json& target) { target = menus; }, usableMenus, {}, &error) != MenuUpdate::Saved) {
        return {fail(restoreIntegrations() ? "studio.error.io" : "studio.error.rollback", error)};
    }
    if (!settings.update([&](Json& target) { target = root; }, &error)) {
        const auto restored = restoreMenus(oldMenus);
        return {fail(restoreIntegrations() && restored ? "studio.error.io" : "studio.error.rollback", error)};
    }
    useLanguage(oldLanguage);
    return changed(state());
}

Outcome Operations::changed(Json reply) const {
    return {std::move(reply), true};
}

std::string Operations::configuredEngine() const {
    return settings.root["engines"]["ffmpeg"].asString();
}

Json Operations::packs() {
    Json::Array items;
    for (const auto* id : {"pdfium", "qpdf", "imagemagick", "resvg", "7zip-extra"}) {
        const auto* info = findEngineInfo(id);
        if (!info) continue;
        const bool ready = findEngine(id).state == EngineState::Ready;
        items.push_back(Json::Object{{"id", id}, {"name", info->name}, {"version", info->version}, {"found", ready}});
    }
    return items;
}

Json Operations::state() {
    const auto menus = loadMenuFile(usableMenus);
    menusRevision_ = menus.revision;
    ownRevision_ = documentRevision(automationsName);
    auto root = defaults(L"settings.json");
    auto own = settings.root;
    const bool sound = repairSettings(own);
    mergeSettings(root, own);
    root["autostart"] = autostart();
    root["shellMenu"] = isShellMenuInstalled();
    root["shellMenuModern"] = modernMenuInstalled();
    Json::Array warnings;
    if (!settings.loadErrorKey.empty()) warnings.emplace_back(settings.loadErrorKey);
    if (!sound || settings.replacedValues) warnings.emplace_back("studio.warning.repaired");
    if (menus.source == MenuSource::Backup) warnings.emplace_back("studio.warning.menus_recovered");
    if (menus.source == MenuSource::DefaultsAfterDamage) warnings.emplace_back("studio.warning.menus_defaults");
    warned_ = !warnings.empty();
    return success(Json::Object{
        {"settings", root}, {"menus", knownMenus(menus.root)}, {"menusRevision", menus.revision},
        {"absent", absentModules()}, {"own", ownActions()}, {"homePath", utf8(homeDir().native())},
        {"processes", processes()}, {"portable", isPortable()},
        {"dataPath", utf8(dataDir().native())}, {"programPath", utf8(executableDir().native())},
        {"logsPath", utf8((localDataDir() / L"logs").native())}, {"systemLight", systemLight()}, {"systemLanguage", systemLanguage()},
        {"ffmpeg", engine}, {"packs", packs()}, {"shellState", shellState()}, {"modernMenu", modernMenuPossible()}, {"warnings", std::move(warnings)}
    });
}

std::optional<Json> Operations::outsideChange() {
    if (documentRevision(L"settings.json") == settings.revision && documentRevision(menusName) == menusRevision_ &&
        documentRevision(automationsName) == ownRevision_) return std::nullopt;
    settings = Settings::load();
    setLanguage(static_cast<const Json&>(settings.root)["language"].asString());
    return state()["data"];
}

Outcome Operations::importAll(const Json& payload) {
    std::string error;
    if (const auto* id = payload.find("confirm")) {
        if (!import_ || id->asInt() != importId_) return {fail("studio.error.schema")};
        const auto bundle = *std::exchange(import_, std::nullopt);
        if (!backup(menusName, L"menus.before-import.json", &error) ||
            !backup(L"settings.json", L"settings.before-import.json", &error)) return {fail("studio.error.io", error)};
        return replaceAll(bundle.settings, bundle.menus);
    }
    const auto file = choose(window, false, false, false);
    if (!file) return {success()};
    return previewImport(*file);
}

Outcome Operations::previewImport(const Path& file) {
    import_ = readBundle(document(file), settings.root, defaults(L"settings.json"));
    if (!import_) return {fail("studio.error.schema")};
    return {success(Json::Object{{"import", Json::Object{
        {"id", ++importId_}, {"file", utf8(file.filename().native())}, {"settings", import_->settings},
        {"menus", knownMenus(import_->menus)}, {"dropped", import_->dropped}
    }}})};
}

Outcome Operations::saveMenus(const Json& payload) {
    std::string error, revision;
    const auto saved = updateMenuFile([&](Json& target) { replaceMenus(target, payload["menus"]); }, usableMenus,
        payload["revision"].asString(), &error, &revision);
    if (saved == MenuUpdate::Conflict) {
        auto reply = fail("studio.error.menu_conflict");
        reply["data"] = state()["data"];
        return {std::move(reply)};
    }
    if (saved == MenuUpdate::Failed) return {fail("studio.error.io", error)};
    menusRevision_ = revision;
    auto outcome = changed(success(Json::Object{{"menusRevision", revision}}));
    outcome.outside = warned_;
    return outcome;
}

Outcome Operations::resetMenu(const Json& payload) {
    const auto& context = payload["context"].asString();
    const auto& process = payload["process"].asString();
    std::string error;
    const auto saved = updateMenuFile([&](Json& menus) {
        if (process.empty()) {
            menus[context] = static_cast<const Json&>(defaultMenus())[context];
        } else {
            auto shared = static_cast<const Json&>(menus)[context];
            menus["overrides"][process][context] = std::move(shared);
        }
    }, usableMenus, {}, &error);
    return saved == MenuUpdate::Saved ? changed(state()) : Outcome{fail("studio.error.io", error)};
}

Outcome Operations::integrate(bool shell, bool enabled) {
    const auto change = shell ? setShellMenu : setAutostart;
    const bool previous = shell ? isShellMenuInstalled() : autostart();
    if (enabled != previous && !change(enabled)) return {fail(shell ? "studio.error.shell" : "studio.error.autostart")};
    std::string error;
    if (!settings.update([&](Json& root) { root[shell ? "shellMenu" : "autostart"] = enabled; }, &error)) {
        return {fail(enabled == previous || change(previous) ? "studio.error.io" : "studio.error.rollback", error)};
    }
    return changed(success(Json::Object{{"shellState", shellState()}}));
}

Json Operations::openTargetFor(const std::string& target) {
    if (target == "home") {
        std::filesystem::create_directories(homeDir());
        return openTarget(homeDir());
    }
    if (target == "program") return openTarget(executableDir());
    if (target == "clearLogs") return clearLogs();
    if (target == "clearClipboard") return clip::Store(clip::storeFolder()).clear() ? success() : fail("studio.error.io");
    if (target == "diagnostics") return copyDiagnostics(window, diagnostics(*this)) ? success() : fail("studio.error.clipboard");
    if (target == "ffmpegLicense") return openTarget(Path(L"https://ffmpeg.org/legal.html"));
    if (target == "chooseFolder" || target == "chooseFfmpeg") {
        const auto selected = choose(window, false, target == "chooseFolder", target == "chooseFfmpeg");
        if (selected && target == "chooseFfmpeg" && !isEnginePath(selected->native())) return fail("studio.error.engine_path");
        return success(selected ? Json(utf8(selected->native())) : Json());
    }
    const auto folder = target == "logs" ? localDataDir() / L"logs" : dataDir();
    std::filesystem::create_directories(folder);
    return openTarget(folder);
}

Json Operations::chooseHome() {
    const auto folder = choose(window, false, true, false);
    if (!folder) return success(Json());
    const auto home = Modules::homeInside(*folder);
    const auto problem = Modules::homeProblem(home);
    return problem.empty() ? success(utf8(home.native())) : fail(problem, utf8(home.native()));
}

Outcome Operations::call(const Request& request) {
    const auto& method = request.method;
    const auto& payload = request.payload;
    try {
        if (method == "getState") return {state()};
        if (method == "testHotkey") return {testHotkey(payload, settings.root)};
        if (method == "openDataFolder") return {openTargetFor(payload["target"].asString())};
        if (method == "exportAll") {
            const auto file = choose(window, true, false, false);
            if (!file) return {success()};
            std::string error;
            const auto bundle = makeBundle(settings.root, loadMenuFile(usableMenus).root);
            return {writeFileAtomic(*file, dumpJson(bundle, 2) + '\n', &error) ? success() : fail("studio.error.io", error)};
        }
        if (method == "importAll") return importAll(payload);
        if (method == "saveMenus") return saveMenus(payload);
        if (method == "setShellMenu" || method == "setAutostart") return integrate(method == "setShellMenu", payload["enabled"].asBool());
        if (method == "setModernMenu") {
            std::thread([enabled = payload["enabled"].asBool(), post = event] {
                const auto result = changeModernMenu(enabled, GetForegroundWindow());
                post(Json::Object{{"modern", Json::Object{{"enabled", modernMenuInstalled()}, {"error", result.error}, {"detail", result.detail}}}});
            }).detach();
            return {success()};
        }
        if (method == "getModules") return {success(modules_.list())};
        if (method == "measureModules") return {success(modules_.measure(payload["selected"]))};
        if (method == "applyModules") {
            modules_.apply(payload["selected"], payload["download"].asBool(), event);
            return {success()};
        }
        if (method == "changeEngine") {
            Modules::changeEngine(payload["id"].asString(), payload["remove"].asBool(), event);
            return {success()};
        }
        if (method == "chooseHome") return {chooseHome()};
        if (method == "moveHome") {
            const Path home = utf8ToWide(payload["folder"].asString()).value_or(L"");
            if (const auto problem = Modules::homeProblem(home); !problem.empty()) return {fail(problem)};
            return {Modules::move(home) ? success() : fail("studio.error.open")};
        }
        const auto& section = payload["section"].asString();
        if (section == "all") return replaceAll(defaults(L"settings.json"), defaultMenus());
        if (section == "menu") return resetMenu(payload);
        const auto standard = defaults(L"settings.json");
        const auto change = [&](Json& root) {
            if (method == "saveSettings") return mergeSettings(root, payload["patch"]);
            const auto mode = static_cast<const Json&>(root)["theme"]["mode"].asString();
            const char* palette = mode == "purple-light" || (mode == "system" && systemLight()) ? "light" : "dark";
            root["theme"][palette] = standard["theme"][palette];
        };
        const auto seen = settings.revision;
        const auto oldLanguage = static_cast<const Json&>(settings.root)["language"].asString();
        std::string error;
        if (!settings.update(change, &error)) return {fail("studio.error.io", error)};
        useLanguage(oldLanguage);
        if (method == "resetSection") return changed(state());
        auto outcome = changed(success());
        outcome.outside = warned_ || settings.replacedRevision != seen;
        return outcome;
    } catch (const setup::Failure& failure) {
        return {fail(failure.key, failure.detail)};
    } catch (const std::exception& failure) {
        return {fail("studio.error.io", failure.what())};
    }
}

}
