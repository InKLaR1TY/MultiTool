#include "core/hotkeys.h"
#include "test.h"

#include <windows.h>

#include <map>
#include <set>

using namespace mt;
using namespace mt::core;

namespace {

struct System {
    std::set<std::pair<unsigned, unsigned>> foreign;
    std::map<int, std::pair<unsigned, unsigned>> own;
    Hotkeys hotkeys{
        [this](int id, const Hotkey& key) {
            const std::pair value{key.modifiers, key.key};
            for (const auto& [other, used] : own) if (other == id || used == value) return false;
            if (foreign.contains(value)) return false;
            own[id] = value;
            return true;
        },
        [this](int id) { own.erase(id); }};

    std::vector<HotkeyProblem> configure(std::string_view text) { return hotkeys.configure(*parseJson(text), 300); }

    std::string actionOf(std::string_view text) const {
        const auto key = parseHotkey(text);
        for (const auto& [id, used] : own) {
            if (used == std::pair{key->modifiers, key->key}) return *hotkeys.action(id);
        }
        return {};
    }
};

}

MT_TEST(hotkeys_swap_without_conflict) {
    System system;
    MT_CHECK(system.configure(R"({"a":"Ctrl+Alt+A","b":"Ctrl+Alt+B"})").empty());
    MT_CHECK(system.configure(R"({"a":"Ctrl+Alt+B","b":"Ctrl+Alt+A"})").empty());
    MT_EQ(system.actionOf("Ctrl+Alt+B"), "a");
    MT_EQ(system.actionOf("Ctrl+Alt+A"), "b");
    MT_CHECK(system.configure(R"({"b":""})").empty());
    MT_CHECK(system.own.empty());
}

MT_TEST(hotkeys_roll_back_only_the_failed_one) {
    System system;
    system.foreign.insert({MOD_CONTROL | MOD_ALT, 'X'});
    MT_CHECK(system.configure(R"({"a":"Ctrl+Alt+A","b":"Ctrl+Alt+B"})").empty());
    auto problems = system.configure(R"({"a":"Ctrl+Alt+X","b":"Ctrl+Alt+C"})");
    MT_EQ(problems.size(), 1U);
    MT_CHECK(problems[0].action == "a" && problems[0].kept && !problems[0].invalid);
    MT_EQ(system.actionOf("Ctrl+Alt+A"), "a");
    MT_EQ(system.actionOf("Ctrl+Alt+C"), "b");
    problems = system.configure(R"({"a":"Ctrl+Alt+X","b":"Ctrl+Alt+A"})");
    MT_EQ(problems.size(), 1U);
    MT_CHECK(problems[0].action == "a" && !problems[0].kept);
    MT_EQ(system.actionOf("Ctrl+Alt+A"), "b");
    MT_EQ(system.own.size(), 1U);
}

MT_TEST(hotkeys_report_invalid_and_duplicate_values) {
    System system;
    MT_CHECK(system.configure(R"({"a":"Ctrl+Alt+A","b":"DoubleShift"})").empty());
    auto problems = system.configure(R"({"a":"nonsense","b":"DoubleShift","c":5,"d":"DoubleShift"})");
    MT_EQ(problems.size(), 3U);
    MT_CHECK(problems[0].action == "a" && problems[0].invalid && problems[0].kept);
    MT_CHECK(problems[1].action == "c" && problems[1].invalid && !problems[1].kept);
    MT_CHECK(problems[2].action == "d" && !problems[2].invalid && !problems[2].kept);
    MT_EQ(system.actionOf("Ctrl+Alt+A"), "a");
}

MT_TEST(hotkeys_pause_releases_and_reports_what_was_taken_meanwhile) {
    System system;
    system.configure(R"({"a":"Ctrl+Alt+A","menu":"DoubleCtrl"})");
    MT_CHECK(system.hotkeys.setPaused(true).empty());
    MT_CHECK(system.own.empty());
    const auto tap = [&](std::uint64_t time) {
        std::size_t fired = 0;
        for (int i = 0; i < 2; ++i) {
            system.hotkeys.onEvent({InputKind::KeyDown, VK_LCONTROL, time + i * 80});
            fired += system.hotkeys.onEvent({InputKind::KeyUp, VK_LCONTROL, time + i * 80 + 30}).size();
        }
        return fired;
    };
    MT_EQ(tap(1000), 0U);
    system.foreign.insert({MOD_CONTROL | MOD_ALT, 'A'});
    const auto problems = system.hotkeys.setPaused(false);
    MT_EQ(problems.size(), 1U);
    MT_EQ(problems[0].action, "a");
    MT_EQ(tap(2000), 1U);
}
