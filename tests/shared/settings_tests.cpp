#include "i18n.h"
#include "ipc.h"
#include "menu.h"
#include "paths.h"
#include "settings.h"
#include "test.h"
#include "win_handle.h"

#include <future>

using namespace mt;

namespace {

class TestData {
public:
    TestData() {
        static unsigned long sequence = 0;
        directory = executableDir() / L"test-data" /
            (L"Настройки " + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64()) + L"-" + std::to_wstring(++sequence));
        const DWORD size = GetEnvironmentVariableW(L"MULTITOOL_DATA_DIR", nullptr, 0);
        if (size) {
            previous.resize(size);
            const DWORD copied = GetEnvironmentVariableW(L"MULTITOOL_DATA_DIR", previous.data(), size);
            previous.resize(copied);
        }
        MT_CHECK(SetEnvironmentVariableW(L"MULTITOOL_DATA_DIR", directory.c_str()));
    }

    ~TestData() {
        SetEnvironmentVariableW(L"MULTITOOL_DATA_DIR", previous.empty() ? nullptr : previous.c_str());
        std::error_code ignored;
        std::filesystem::remove_all(directory, ignored);
        std::filesystem::remove(directory.parent_path(), ignored);
    }

    std::filesystem::path directory;

private:
    std::wstring previous;
};

}

MT_TEST(settings_defaults_match_stage_one_plan) {
    const TestData data;
    const auto expected = parseJson(R"({
  "version": 1, "language": "system", "autostart": false, "firstRunDone": false,
  "theme": { "mode": "purple-dark", "accent": "#7C4DFF", "dark": { "background": "#15121C", "surface": "#1F1A2B", "text": "#ECE8F5" }, "light": {}, "radius": 10, "fontSize": 14, "density": 1.0, "animations": true },
  "menu": { "styleHold": "radial", "styleClick": "radial", "styleTray": "radial", "innerRadius": 36, "ringWidth": 86, "outerRingWidth": 76, "labels": true, "icons": true, "maxPerRing": 8 },
  "gesture": { "enabled": true, "button": "middle", "holdMs": 180, "moveTolerance": 6, "instantIn": ["explorer.exe"], "exclude": ["blender.exe", "acad.exe", "LTspice.exe", "FreeCAD.exe", "SLDWORKS.exe", "Photoshop.exe"] },
  "hotkeys": { "menu": "DoubleCtrl", "text.layout": "DoubleShift", "clip.history": "Ctrl+Alt+V", "screen.text": "Ctrl+Alt+T", "text.autolayout": "Ctrl+Alt+A" }, "doubleTapMs": 300,
  "text": { "exclude": ["WindowsTerminal.exe", "cmd.exe", "powershell.exe", "pwsh.exe", "mstsc.exe"], "autoLayout": false, "autoExclude": ["Code.exe", "devenv.exe", "idea64.exe", "pycharm64.exe", "notepad++.exe", "sublime_text.exe", "KeePass.exe", "KeePassXC.exe", "1Password.exe", "Bitwarden.exe"] },
  "screen": { "folder": "", "recordFolder": "", "format": "png", "cursor": false, "colorFormat": "hex", "fps": 30, "recordCursor": true },
  "clipboard": { "enabled": false, "paused": false, "items": 300, "days": 30, "megabytes": 200, "images": true, "files": true, "exclude": ["KeePass.exe", "KeePassXC.exe", "1Password.exe", "Bitwarden.exe"] },
  "media": { "folder": "" }, "shellMenu": false, "shellMenuModern": false, "disabledActions": [], "engines": { "ffmpeg": "" }
})");
    MT_CHECK(expected);
    const auto settings = Settings::load();
    MT_CHECK(settings.loadErrorKey.empty());
    MT_EQ(settings.root, *expected);
}

MT_TEST(settings_fill_defaults_and_preserve_unknown_keys) {
    const TestData data;
    MT_CHECK(writeFileAtomic(data.directory / L"settings.json", R"({"language":"en","custom":{"counter":4},"menu":{"ringWidth":80,"custom":true}})"));
    const auto settings = Settings::load();
    MT_CHECK(settings.loadErrorKey.empty());
    MT_EQ(settings.root["language"].asString(), "en");
    MT_EQ(settings.root["menu"]["ringWidth"].asInt(), 80);
    MT_EQ(settings.root["menu"]["innerRadius"].asInt(), 36);
    MT_CHECK(settings.root["menu"]["custom"].asBool());
    MT_EQ(settings.root["custom"]["counter"].asInt(), 4);
    MT_EQ(settings.root["gesture"]["holdMs"].asInt(), 180);
    MT_EQ(settings.theme().accent, 0x7C4DFFU);
    MT_EQ(settings.theme().fontSize, 14.0F);
}

MT_TEST(settings_migrate_removed_theme_keys_and_round_trip_unknown_keys) {
    const TestData data;
    const auto primary = data.directory / L"settings.json";
    MT_CHECK(writeFileAtomic(primary, R"({
        "theme":{
            "background":"#202122","surface":"#252627","text":"#F0F0F0",
            "surfaceHover":"#000000","accentText":"#000000","textMuted":"#000000",
            "border":"#000000","danger":"#000000",
            "dark":{"surface":"#303132","custom":true},
            "light":{"background":"#FDFDFD","custom":false},
            "custom":7
        },
        "custom":{"name":"preserved"}
    })"));
    const auto settings = Settings::load();
    MT_CHECK(settings.loadErrorKey.empty());
    const auto& theme = settings.root["theme"];
    for (const auto key : {"background", "surface", "text", "surfaceHover", "accentText", "textMuted", "border", "danger"}) {
        MT_CHECK(!theme.find(key));
    }
    MT_EQ(theme["dark"]["background"].asString(), "#202122");
    MT_EQ(theme["dark"]["surface"].asString(), "#303132");
    MT_EQ(theme["dark"]["text"].asString(), "#F0F0F0");
    MT_CHECK(theme["dark"]["custom"].asBool());
    MT_CHECK(theme["light"]["custom"].isBool());
    MT_EQ(theme["light"]["background"].asString(), "#FDFDFD");
    MT_EQ(theme["custom"].asInt(), 7);
    MT_EQ(settings.root["custom"]["name"].asString(), "preserved");
    std::string error;
    MT_CHECK(settings.save(&error));
    const auto contents = readFile(primary);
    MT_CHECK(contents);
    const auto persisted = parseJson(*contents);
    MT_CHECK(persisted);
    MT_EQ(*persisted, settings.root);
    MT_EQ(Settings::load().root, settings.root);
}

MT_TEST(settings_migrate_legacy_colors_with_invalid_dark_overrides) {
    const TestData data;
    MT_CHECK(writeFileAtomic(data.directory / L"settings.json",
        R"({"theme":{"dark":false,"background":"#202122"},"language":"en"})"));
    const auto settings = Settings::load();
    MT_CHECK(settings.loadErrorKey.empty());
    MT_EQ(settings.root["language"].asString(), "en");
    MT_CHECK(!settings.root["theme"].find("background"));
    MT_EQ(settings.theme().background, 0x202122U);
    MT_EQ(settings.theme().surface, 0x1F1A2BU);
}

MT_TEST(translation_catalog_merges_all_matching_files_and_rejects_duplicate_keys) {
    const TestData data;
    const auto& directory = data.directory;
    MT_CHECK(writeFileAtomic(directory / L"en.json", R"({"base":"base title"})"));
    MT_CHECK(writeFileAtomic(directory / L"first.en.json", R"({"first":"first title"})"));
    MT_CHECK(writeFileAtomic(directory / L"second.en.json", R"({"second":"second title"})"));
    MT_CHECK(writeFileAtomic(directory / L"second.ru.json", R"({"first":"other language"})"));
    MT_CHECK(writeFileAtomic(directory / L"en.json.bak", "ignored"));
    std::string error;
    const auto merged = loadCatalog(directory, "en", &error);
    MT_CHECK(merged && error.empty());
    MT_EQ(merged->asObject().size(), 3U);
    MT_EQ((*merged)["base"].asString(), "base title");
    MT_EQ((*merged)["first"].asString(), "first title");
    MT_EQ((*merged)["second"].asString(), "second title");

    MT_CHECK(writeFileAtomic(directory / L"second.en.json", R"({"base":"duplicate from base"})"));
    MT_CHECK(!loadCatalog(directory, "en", &error));
    MT_EQ(error, "i18n.duplicate_key: base");
    MT_CHECK(writeFileAtomic(directory / L"second.en.json", R"({"first":"duplicate between areas"})"));
    MT_CHECK(!loadCatalog(directory, "en", &error));
    MT_EQ(error, "i18n.duplicate_key: first");
    MT_CHECK(writeFileAtomic(directory / L"second.en.json", R"({"second":"one","second":"two"})"));
    MT_CHECK(!loadCatalog(directory, "en", &error));
    MT_CHECK(error.find("Duplicate object key") != std::string::npos);
}

MT_TEST(settings_load_backup_and_report_recovery) {
    const TestData data;
    const auto primary = data.directory / L"settings.json";
    const auto backup = data.directory / L"settings.json.bak";
    MT_CHECK(writeFileAtomic(primary, "broken"));
    MT_CHECK(writeFileAtomic(backup, R"({"language":"en","backupOnly":true})"));
    auto recovered = Settings::load();
    MT_EQ(recovered.loadErrorKey, "error.settings.recovered");
    MT_CHECK(!recovered.loadErrorDetail.empty());
    MT_EQ(std::as_const(recovered.root)["language"].asString(), "en");
    MT_CHECK(std::as_const(recovered.root)["backupOnly"].asBool());
    const auto oldBackup = readFile(backup);
    recovered.root["language"] = "ru";
    MT_CHECK(recovered.save(nullptr));
    MT_EQ(readFile(backup), oldBackup);
    MT_CHECK(Settings::load().loadErrorKey.empty());
}

MT_TEST(settings_unreadable_without_valid_backup_reports_defaults) {
    const TestData data;
    MT_CHECK(writeFileAtomic(data.directory / L"settings.json", "[]"));
    MT_CHECK(writeFileAtomic(data.directory / L"settings.json.bak", "{]"));
    const auto settings = Settings::load();
    MT_EQ(settings.loadErrorKey, "error.settings.unreadable");
    MT_CHECK(settings.loadErrorDetail.find("settings.json.bak") != std::string::npos);
    MT_EQ(settings.root["language"].asString(), "system");
}

MT_TEST(settings_atomic_save_keeps_previous_version) {
    const TestData data;
    auto settings = Settings::load();
    MT_CHECK(settings.loadErrorKey.empty());
    settings.root["counter"] = 1;
    std::string error;
    MT_CHECK(settings.save(&error));
    const auto initial = readFile(data.directory / L"settings.json");
    MT_CHECK(initial);
    settings.root["counter"] = 2;
    MT_CHECK(settings.save(&error));
    const auto updated = Settings::load();
    MT_EQ(updated.root["counter"].asInt(), 2);
    MT_EQ(readFile(data.directory / L"settings.json.bak"), initial);
    for (const auto& entry : std::filesystem::directory_iterator(data.directory)) {
        MT_CHECK(entry.path().filename().native().find(L".tmp-") == std::wstring::npos);
    }
}

MT_TEST(settings_concurrent_saves_serialize_primary_and_backup) {
    const TestData data;
    auto first = Settings::load();
    auto second = first;
    first.root["revision"] = 14;
    second.root["revision"] = 21;
    auto pending = std::async(std::launch::async, [&] { return first.save(nullptr); });
    const auto saved = second.save(nullptr);
    MT_CHECK(pending.get());
    MT_CHECK(saved);
    const auto current = Settings::load();
    const auto backup = readFile(data.directory / L"settings.json.bak");
    MT_CHECK(backup);
    const auto previous = parseJson(*backup);
    MT_CHECK(previous);
    MT_EQ(current.root["revision"].asInt() + (*previous)["revision"].asInt(), 35);
}

MT_TEST(atomic_replace_failure_cleans_temp) {
    const TestData data;
    const auto target = data.directory / L"directory";
    std::filesystem::create_directories(target);
    std::string error;
    MT_CHECK(!writeFileAtomic(target, "data", &error));
    MT_CHECK(error.starts_with("file.replace"));
    MT_CHECK(std::filesystem::is_directory(target));
    for (const auto& entry : std::filesystem::directory_iterator(data.directory)) {
        MT_EQ(entry.path(), target);
    }
}

MT_TEST(data_directory_override_and_portable_mode) {
    const auto flag = executableDir() / L"portable.flag";
    const bool alreadyPortable = isPortable();
    if (!alreadyPortable) {
        const auto roaming = dataDir();
        MT_CHECK(roaming.filename() == L"MultiTool" || roaming.filename() == L"Data");
        MT_CHECK(localDataDir().filename() == L"MultiTool" || localDataDir().filename() == L"Data");
    }
    const WinHandle marker(alreadyPortable ? nullptr : CreateFileW(flag.c_str(), GENERIC_WRITE | DELETE,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, CREATE_NEW,
        FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, nullptr));
    MT_CHECK(alreadyPortable || marker);
    MT_CHECK(isPortable());
    MT_EQ(dataDir(), executableDir());
    MT_EQ(localDataDir(), executableDir());
    const TestData overridden;
    MT_EQ(dataDir(), overridden.directory);
    MT_EQ(localDataDir(), overridden.directory);
}

MT_TEST(settings_updates_from_several_writers_all_survive) {
    const TestData data;
    std::vector<std::future<bool>> writers;
    for (int writer = 0; writer < 4; ++writer) {
        writers.push_back(std::async(std::launch::async, [writer] {
            auto settings = Settings::load();
            bool saved = true;
            for (int step = 0; step < 5; ++step) {
                std::string error;
                const auto key = "key" + std::to_string(writer) + "-" + std::to_string(step);
                saved = settings.update([&](Json& root) { root[key] = step; }, &error) && saved;
            }
            return saved;
        }));
    }
    for (auto& writer : writers) MT_CHECK(writer.get());
    const auto settings = Settings::load();
    for (int writer = 0; writer < 4; ++writer) for (int step = 0; step < 5; ++step) {
        MT_CHECK(settings.root.find("key" + std::to_string(writer) + "-" + std::to_string(step)));
    }
}

MT_TEST(new_default_hotkeys_yield_to_the_users_own) {
    const TestData data;
    MT_CHECK(writeFileAtomic(dataDir() / L"settings.json", R"({"version":1,"hotkeys":{"menu":"DoubleCtrl","text.translit":"Ctrl+Alt+T"}})"));
    const auto settings = Settings::load();
    MT_EQ(settings.root["hotkeys"]["screen.text"].asString(), "");
    MT_EQ(settings.root["hotkeys"]["clip.history"].asString(), "Ctrl+Alt+V");
}

MT_TEST(saved_menus_get_new_items_once) {
    const TestData data;
    MT_CHECK(writeFileAtomic(dataDir() / L"menus.json", R"({"none":{"id":"none","children":[{"id":"x","action":"palette.input"}]},
        "text":{"id":"text","children":[]},"files":{"id":"files","children":[{"id":"menu.image","children":[]}]},"tray":{"id":"tray","children":[{"id":"clip.history"}]}})"));
    auto menus = loadMenuFile().root;
    MT_EQ(menus["none"]["children"].asArray().size(), 10u);
    MT_EQ(menus["text"]["children"].asArray().size(), 5u);
    MT_EQ(menus["files"]["children"].asArray().size(), 3u);
    MT_EQ(menus["files"]["children"].asArray()[0]["children"].asArray().size(), 4u);
    MT_EQ(menus["tray"]["children"].asArray().size(), 2u);
    MT_CHECK(updateMenuFile([](Json& root) { root["none"]["children"].asArray().pop_back(); }) == MenuUpdate::Saved);
    MT_EQ(loadMenuFile().root["none"]["children"].asArray().size(), 9u);
}

MT_TEST(menus_keep_items_removed_before_the_update) {
    const TestData data;
    MT_CHECK(writeFileAtomic(dataDir() / L"menus.json", R"({"version":2,"none":{"id":"none","children":[{"id":"x","action":"palette.input"}]},
        "text":{"id":"text","children":[]},"files":{"id":"files","children":[{"id":"menu.image","children":[]}]},"tray":{"id":"tray","children":[]}})"));
    const auto menus = loadMenuFile().root;
    const auto& none = menus["none"]["children"].asArray();
    MT_EQ(none.size(), 8u);
    for (const auto& node : none) MT_CHECK(node["id"].asString() != "menu.screen" && node["id"].asString() != "clip.history");
    MT_EQ(menus["files"]["children"].asArray()[0]["children"].asArray().size(), 1u);
    MT_EQ(menus["files"]["children"].asArray()[1]["id"].asString(), "menu.file_tools");
    MT_CHECK(menus["tray"]["children"].asArray().empty());
}

MT_TEST(menus_from_the_previous_version_get_the_file_lockers) {
    const TestData data;
    MT_CHECK(writeFileAtomic(dataDir() / L"menus.json", R"({"version":3,"none":{"id":"none","children":[]},"text":{"id":"text","children":[]},
        "files":{"id":"files","children":[{"id":"menu.file_tools","children":[{"id":"file.rename","action":"file.rename"}]}]},"tray":{"id":"tray","children":[]}})"));
    const auto menus = loadMenuFile().root;
    const auto& tools = menus["files"]["children"].asArray()[0]["children"].asArray();
    MT_EQ(tools.size(), 2u);
    MT_EQ(tools[1]["id"].asString(), "file.lockers");
    MT_EQ(menus["none"]["children"].asArray().size(), 3u);
    MT_EQ(menus["none"]["children"].asArray()[0]["id"].asString(), "menu.auto");
}

MT_TEST(menu_file_falls_back_to_backup_and_detects_conflicts) {
    const TestData data;
    MT_CHECK(loadMenuFile().source == MenuSource::Defaults);
    std::string error, first, second;
    MT_CHECK(updateMenuFile([](Json& menus) { menus["mark"] = 1; }, {}, {}, &error, &first) == MenuUpdate::Saved);
    MT_CHECK(updateMenuFile([](Json& menus) { menus["mark"] = 2; }, {}, first, &error, &second) == MenuUpdate::Saved);
    MT_CHECK(updateMenuFile([](Json& menus) { menus["mark"] = 3; }, {}, first, &error) == MenuUpdate::Conflict);
    const auto current = loadMenuFile();
    MT_EQ(current.root["mark"].asInt(), 2);
    MT_CHECK(writeFileAtomic(dataDir() / L"menus.json", "{broken"));
    const auto restored = loadMenuFile();
    MT_CHECK(restored.source == MenuSource::Backup);
    MT_EQ(restored.root["mark"].asInt(), 1);
}

MT_TEST(another_data_folder_has_its_own_pipe) {
    MT_EQ(pipeName() == sessionPipeName(), true);
    const TestData data;
    const auto own = pipeName();
    MT_CHECK(own != sessionPipeName() && own == pipeName());
    MT_CHECK(SetEnvironmentVariableW(L"MULTITOOL_DATA_DIR", (data.directory.native() + L"\\").c_str()));
    MT_CHECK(own == pipeName());
    MT_CHECK(SetEnvironmentVariableW(L"MULTITOOL_DATA_DIR", (data.directory / L"x").c_str()));
    MT_CHECK(own != pipeName());
}

MT_TEST(a_file_held_for_a_moment_is_still_replaced) {
    const TestData data;
    const auto file = data.directory / L"held.txt";
    MT_CHECK(writeFileAtomic(file, "old"));
    std::string error;
    {
        const WinHandle held(CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr));
        MT_CHECK(held);
        const auto started = GetTickCount64();
        MT_CHECK(!writeFileAtomic(file, "new", &error));
        MT_CHECK(GetTickCount64() - started >= 150);
        MT_CHECK(error.starts_with("file.replace"));
    }
    WinHandle brief(CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr));
    MT_CHECK(brief);
    auto release = std::async(std::launch::async, [&] { Sleep(60); brief.reset(); });
    MT_CHECK(writeFileAtomic(file, "new", &error));
    release.get();
    MT_EQ(readFile(file).value(), "new");
    MT_CHECK(SetFileAttributesW(file.c_str(), FILE_ATTRIBUTE_READONLY));
    const auto started = GetTickCount64();
    MT_CHECK(!writeFileAtomic(file, "more"));
    MT_CHECK(GetTickCount64() - started < 150);
    MT_CHECK(SetFileAttributesW(file.c_str(), FILE_ATTRIBUTE_NORMAL));
    MT_EQ(std::distance(std::filesystem::directory_iterator(data.directory), {}), 1);
}
