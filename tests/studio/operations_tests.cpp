#include "convert.h"
#include "operations.h"
#include "paths.h"
#include "test.h"

using namespace mt;
using namespace mt::studio;

namespace {

class TestData {
public:
    TestData() {
        static int sequence = 0;
        directory = executableDir() / L"test-data" / (L"studio " + std::to_wstring(GetCurrentProcessId()) + L"-" +
            std::to_wstring(GetTickCount64()) + L"-" + std::to_wstring(++sequence));
        wchar_t value[32768]{};
        if (GetEnvironmentVariableW(L"MULTITOOL_DATA_DIR", value, 32768)) previous = value;
        MT_CHECK(SetEnvironmentVariableW(L"MULTITOOL_DATA_DIR", directory.c_str()));
        std::filesystem::create_directories(directory);
    }

    ~TestData() {
        SetEnvironmentVariableW(L"MULTITOOL_DATA_DIR", previous.empty() ? nullptr : previous.c_str());
        std::error_code ignored;
        std::filesystem::remove_all(directory, ignored);
    }

    void write(const wchar_t* name, std::string_view text) const { MT_CHECK(writeFileAtomic(directory / name, text)); }
    Json read(const wchar_t* name) const { return *parseJson(*readFile(directory / name)); }

    int copies(std::wstring_view prefix) const {
        int count = 0;
        for (const auto& entry : std::filesystem::directory_iterator(directory)) {
            count += entry.path().filename().native().starts_with(prefix);
        }
        return count;
    }

    std::filesystem::path directory;

private:
    std::wstring previous;
};

Json ask(Operations& operations, std::string method, Json payload = Json::Object{}) {
    return operations.call({1, std::move(method), std::move(payload)}).reply;
}

Json patch(std::string_view text) { return Json::Object{{"patch", *parseJson(text)}}; }

bool warns(const Json& reply, std::string_view key) {
    for (const auto& item : reply["data"]["warnings"].asArray()) if (item.asString() == key) return true;
    return false;
}

}

MT_TEST(saving_a_setting_keeps_changes_made_elsewhere) {
    const TestData data;
    Operations operations;
    MT_CHECK(ask(operations, "saveSettings", patch(R"({"theme":{"radius":3}})"))["ok"].asBool());
    data.write(L"settings.json", R"({"theme":{"radius":3,"fontSize":16},"futureKey":{"x":1}})");
    const auto outcome = operations.call({1, "saveSettings", patch(R"({"theme":{"radius":7}})")});
    MT_CHECK(outcome.reply["ok"].asBool());
    MT_CHECK(outcome.notifyCore);
    MT_CHECK(outcome.outside);
    const auto saved = data.read(L"settings.json");
    MT_EQ(saved["theme"]["radius"].asInt(), 7);
    MT_EQ(saved["theme"]["fontSize"].asInt(), 16);
    MT_EQ(saved["futureKey"]["x"].asInt(), 1);
    MT_CHECK(!operations.call({1, "saveSettings", patch(R"({"theme":{"radius":8}})")}).outside);
}

MT_TEST(a_change_outside_is_reported_once) {
    const TestData data;
    Operations operations;
    ask(operations, "saveSettings", patch(R"({"theme":{"radius":3}})"));
    ask(operations, "getState");
    MT_CHECK(!operations.outsideChange());
    data.write(L"settings.json", R"({"theme":{"radius":12}})");
    const auto state = operations.outsideChange();
    MT_CHECK(state);
    MT_EQ((*state)["settings"]["theme"]["radius"].asInt(), 12);
    MT_CHECK(!operations.outsideChange());
}

MT_TEST(menus_changed_elsewhere_are_not_overwritten) {
    const TestData data;
    Operations operations;
    const auto state = ask(operations, "getState")["data"];
    auto menus = state["menus"];
    menus["text"]["children"] = Json::Array{};
    const auto saved = ask(operations, "saveMenus", Json::Object{{"menus", menus}, {"revision", state["menusRevision"]}});
    MT_CHECK(saved["ok"].asBool());
    const auto refused = ask(operations, "saveMenus", Json::Object{{"menus", state["menus"]}, {"revision", state["menusRevision"]}});
    MT_CHECK(!refused["ok"].asBool());
    MT_EQ(refused["error"].asString(), "studio.error.menu_conflict");
    MT_CHECK(refused["data"]["menus"]["text"]["children"].asArray().empty());
    MT_CHECK(data.read(L"menus.json")["text"]["children"].asArray().empty());
}

MT_TEST(damaged_menus_can_be_seen_and_reset) {
    const TestData data;
    data.write(L"menus.json", "{broken");
    Operations operations;
    const auto state = ask(operations, "getState");
    MT_CHECK(state["ok"].asBool());
    MT_CHECK(warns(state, "studio.warning.menus_defaults"));
    MT_CHECK(ask(operations, "resetSection", Json::Object{{"section", "menu"}, {"context", "text"}, {"process", ""}})["ok"].asBool());
    MT_CHECK(usableMenus(data.read(L"menus.json")));
    MT_EQ(data.copies(L"menus.json.corrupt-"), 1);
    MT_CHECK(!warns(ask(operations, "getState"), "studio.warning.menus_defaults"));
    ask(operations, "resetSection", Json::Object{{"section", "menu"}, {"context", "files"}, {"process", ""}});
    data.write(L"menus.json", R"({"text":5})");
    MT_CHECK(warns(ask(operations, "getState"), "studio.warning.menus_recovered"));
}

MT_TEST(settings_of_wrong_types_are_shown_as_defaults) {
    const TestData data;
    data.write(L"settings.json", R"({"theme":5,"gesture":{"holdMs":"x"},"hotkeys":[],"engines":{"ffmpeg":7},"doubleTapMs":400})");
    Operations operations;
    const auto state = ask(operations, "getState");
    MT_CHECK(state["ok"].asBool());
    MT_CHECK(warns(state, "studio.warning.repaired"));
    const auto& settings = state["data"]["settings"];
    MT_CHECK(validSettings(settings));
    MT_EQ(settings["gesture"]["holdMs"].asInt(), 180);
    MT_EQ(settings["doubleTapMs"].asInt(), 400);
    const auto outcome = operations.call({1, "saveSettings", patch(R"({"theme":{"radius":4},"gesture":{"holdMs":200}})")});
    MT_CHECK(outcome.reply["ok"].asBool());
    MT_CHECK(outcome.outside);
    MT_CHECK(operations.state()["data"]["warnings"].asArray().empty());
    MT_EQ(data.read(L"settings.json")["theme"]["radius"].asInt(), 4);
}

MT_TEST(a_damaged_settings_file_is_kept_on_save) {
    const TestData data;
    data.write(L"settings.json", "{broken");
    Operations operations;
    MT_CHECK(ask(operations, "saveSettings", patch(R"({"theme":{"radius":4}})"))["ok"].asBool());
    MT_EQ(data.copies(L"settings.json.corrupt-"), 1);
}

MT_TEST(import_accepts_the_programs_own_export_and_drops_the_engine) {
    const TestData data;
    data.write(L"settings.json", R"({"futureKey":1,"engines":{"ffmpeg":"C:\\Mine\\ffmpeg.exe"},"theme":{"radius":6}})");
    Operations operations;
    auto exported = makeBundle(operations.settings.root, loadMenuFile(usableMenus).root);
    exported["settings"]["engines"]["ffmpeg"] = "\\\\192.0.2.1\\share\\ffmpeg.exe";
    exported["settings"]["theme"]["radius"] = 9;
    data.write(L"export.json", dumpJson(exported));
    const auto reply = operations.previewImport(data.directory / L"export.json").reply;
    MT_CHECK(reply["ok"].asBool());
    const auto& preview = reply["data"]["import"];
    MT_EQ(preview["settings"]["engines"]["ffmpeg"].asString(), "C:\\Mine\\ffmpeg.exe");
    MT_EQ(preview["settings"]["theme"]["radius"].asInt(), 9);
    MT_EQ(preview["settings"]["futureKey"].asInt(), 1);
    MT_EQ(preview["dropped"].asArray().size(), size_t{1});
    MT_EQ(data.read(L"settings.json")["theme"]["radius"].asInt(), 6);
    MT_CHECK(!ask(operations, "importAll", Json::Object{{"confirm", 99}})["ok"].asBool());
}

MT_TEST(a_big_menu_is_accepted) {
    const TestData data;
    Operations operations;
    const auto state = ask(operations, "getState")["data"];
    auto menus = state["menus"];
    for (int program = 0; program < 250; ++program) {
        auto shared = static_cast<const Json&>(menus)["text"];
        shared["children"].asArray().front()["note"] = std::string(4096, 'x');
        menus["overrides"]["program" + std::to_string(program) + ".exe"]["text"] = std::move(shared);
    }
    const auto text = dumpJson(Json::Object{{"id", 3}, {"method", "saveMenus"},
        {"payload", Json::Object{{"menus", menus}, {"revision", state["menusRevision"]}}}});
    MT_CHECK(text.size() > 1024 * 1024);
    const auto request = decode(text);
    MT_CHECK(request);
    MT_CHECK(operations.call(*request).reply["ok"].asBool());
}

MT_TEST(a_message_over_the_limit_gets_an_error) {
    const auto reply = refusal("{\"id\":7,\"method\":\"saveMenus\",\"payload\":\"" + std::string(messageLimit, 'x') + "\"}");
    MT_CHECK(reply);
    MT_EQ((*reply)["id"].asInt(), 7);
    MT_EQ((*reply)["error"].asString(), "studio.error.too_large");
}

MT_TEST(engine_paths_must_be_local_ffmpeg) {
    MT_CHECK(!isEnginePath(L"\\\\192.0.2.1\\share\\ffmpeg.exe"));
    MT_CHECK(!isEnginePath(L"\\\\?\\UNC\\192.0.2.1\\share\\ffmpeg.exe"));
    MT_CHECK(!isEnginePath(L"//192.0.2.1/share/ffmpeg.exe"));
    MT_CHECK(!isEnginePath(L"ffmpeg.exe"));
    MT_CHECK(!isEnginePath(L"C:ffmpeg.exe"));
    MT_CHECK(!isEnginePath(L"C:\\Windows\\System32\\cmd.exe"));
    MT_CHECK(isEnginePath(L"C:\\Tools\\FFmpeg.exe"));
    const auto started = GetTickCount64();
    const auto standard = findFfmpeg();
    MT_CHECK(findFfmpeg(L"\\\\192.0.2.1\\share\\ffmpeg.exe") == standard);
    MT_CHECK(findFfmpeg(L"C:\\Windows\\System32\\cmd.exe") == standard);
    MT_CHECK(GetTickCount64() - started < 3000);
}
