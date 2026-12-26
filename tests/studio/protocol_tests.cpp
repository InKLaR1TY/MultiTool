#include "protocol.h"
#include "paths.h"
#include "settings.h"
#include "test.h"

using namespace mt;
using namespace mt::studio;

namespace {

bool accepts(std::string_view method, std::string_view payload) {
    return decode("{\"id\":1,\"method\":\"" + std::string(method) + "\",\"payload\":" + std::string(payload) + "}").has_value();
}

bool settingsOk(std::string_view text) { return validSettings(*parseJson(text)); }

Json shippedMenus() {
    return *parseJson(*readFile(assetsDir() / L"defaults" / L"menus.json"));
}

Json branch(int levels) {
    Json node = Json::Object{{"id", "n" + std::to_string(levels)}, {"children", Json::Array{}}};
    if (levels > 1) node["children"] = Json::Array{branch(levels - 1)};
    return node;
}

}

MT_TEST(studio_accepts_only_known_methods_with_exact_payloads) {
    MT_CHECK(accepts("getState", "{}"));
    MT_CHECK(!accepts("getState", R"({"x":1})"));
    MT_CHECK(!accepts("runCommand", "{}"));
    MT_CHECK(accepts("setAutostart", R"({"enabled":true})"));
    MT_CHECK(!accepts("setAutostart", R"({"enabled":1})"));
    MT_CHECK(accepts("openDataFolder", R"({"target":"logs"})"));
    MT_CHECK(!accepts("openDataFolder", R"({"target":"C:\\Windows"})"));
    MT_CHECK(accepts("testHotkey", R"({"action":"menu","key":"DoubleCtrl"})"));
    MT_CHECK(!accepts("testHotkey", R"({"action":"menu","key":"K"})"));
    MT_CHECK(accepts("resetSection", R"({"section":"menu","context":"text","process":""})"));
    MT_CHECK(!accepts("resetSection", R"({"section":"menu","context":"text","process":"../x.exe"})"));
    MT_CHECK(!accepts("saveSettings", R"({"patch":{"autostart":true}})"));
    MT_CHECK(!accepts("saveSettings", R"({"patch":{"unknown":true}})"));
    MT_CHECK(!decode(R"({"id":0,"method":"getState","payload":{}})"));
    MT_CHECK(!decode(R"({"id":1,"method":"getState","payload":{},"extra":1})"));
    MT_CHECK(!decode("not json"));
    MT_CHECK(!decode(std::string(1024 * 1024 + 1, ' ')));
}

MT_TEST(studio_checks_optional_engine_requests) {
    MT_CHECK(accepts("changeEngine", R"({"id":"whisper-base","remove":false})"));
    MT_CHECK(!accepts("changeEngine", R"({"id":"../other","remove":false})"));
    MT_CHECK(!accepts("changeEngine", R"({"id":"yt-dlp","remove":1})"));
    MT_CHECK(!accepts("changeEngine", R"({"id":"yt-dlp","remove":true,"folder":"C:/other"})"));
}

MT_TEST(studio_reports_the_id_of_a_refused_message) {
    MT_EQ(messageId(R"({"id":7,"method":"bad"})").value_or(0), 7);
    MT_CHECK(!messageId(R"({"id":"7"})"));
    MT_CHECK(!messageId("[]"));
    MT_CHECK(!messageId("broken"));
}

MT_TEST(studio_checks_setting_ranges) {
    MT_CHECK(settingsOk(R"({"menu":{"innerRadius":24,"ringWidth":110,"outerRingWidth":50,"maxPerRing":12,"labels":false,"compatibility":true}})"));
    MT_CHECK(!settingsOk(R"({"menu":{"innerRadius":23}})"));
    MT_CHECK(!settingsOk(R"({"menu":{"styleHold":"cube"}})"));
    MT_CHECK(settingsOk(R"({"theme":{"mode":"system","accent":"#A0b1C2","density":0.85,"radius":0,"light":{"text":"#000000"}}})"));
    MT_CHECK(!settingsOk(R"({"theme":{"accent":"red"}})"));
    MT_CHECK(!settingsOk(R"({"theme":{"density":0.9}})"));
    MT_CHECK(settingsOk(R"({"gesture":{"holdMs":100,"exclude":["a b.exe"]},"doubleTapMs":500})"));
    MT_CHECK(!settingsOk(R"({"gesture":{"exclude":["C:\\a.exe"]}})"));
    MT_CHECK(settingsOk(R"({"converter":{"destination":"folder","folder":"D:\\Out","rememberFormat":true}})"));
    MT_CHECK(settingsOk(R"({"actionParams":{"text.lorem":{"paragraphs":3}},"hotkeys":{"text.upper":"Ctrl+Alt+U","menu":""}})"));
    MT_CHECK(validSettings(*parseJson(*readFile(assetsDir() / L"defaults" / L"settings.json"))));
}

MT_TEST(studio_checks_menu_trees) {
    auto menus = shippedMenus();
    MT_CHECK(validMenus(menus));
    menus["overrides"]["chrome.exe"]["text"] = Json::Object{{"id", "text"}, {"children", Json::Array{branch(3)}}};
    MT_CHECK(validMenus(menus));
    menus["overrides"]["chrome.exe"]["text"]["children"] = Json::Array{branch(4)};
    MT_CHECK(!validMenus(menus));
    menus = shippedMenus();
    menus["overrides"]["chrome"] = Json::Object{};
    MT_CHECK(!validMenus(menus));
    menus = shippedMenus();
    menus["text"]["children"] = Json::Array{branch(1), branch(1)};
    MT_CHECK(!validMenus(menus));
    menus = shippedMenus();
    menus["extra"] = Json::Object{};
    MT_CHECK(!validMenus(menus));
}

MT_TEST(studio_parses_hotkeys) {
    const auto keys = parseHotkey("Ctrl+Shift+K");
    MT_CHECK(keys);
    MT_EQ(keys->first, static_cast<UINT>(MOD_CONTROL | MOD_SHIFT));
    MT_EQ(keys->second, static_cast<UINT>('K'));
    MT_EQ(parseHotkey("Win+F24")->second, static_cast<UINT>(VK_F24));
    for (const auto text : {"K", "Ctrl+", "Ctrl+Ctrl+K", "Ctrl+F25", "Ctrl+F01", "Hyper+K", ""}) MT_CHECK(!parseHotkey(text));
}

MT_TEST(studio_accepts_files_with_keys_from_another_version) {
    MT_CHECK(settingsOk(R"({"futureKey":{"x":1}})"));
    auto menus = shippedMenus();
    menus["text"]["children"].asArray().front()["hint"] = "x";
    MT_CHECK(validMenus(menus));
}

MT_TEST(studio_answers_a_message_that_is_too_large) {
    MT_EQ(messageId("{\"id\":7,\"method\":\"saveMenus\",\"payload\":\"" + std::string(1024 * 1024, 'x') + "\"}").value_or(0), 7);
}

MT_TEST(studio_refuses_engine_paths_outside_local_ffmpeg) {
    MT_CHECK(!settingsOk(R"({"engines":{"ffmpeg":"\\\\192.0.2.1\\share\\ffmpeg.exe"}})"));
    MT_CHECK(!settingsOk(R"({"engines":{"ffmpeg":"C:\\Windows\\System32\\cmd.exe"}})"));
}
