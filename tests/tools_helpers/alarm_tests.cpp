#include "support.h"

#include <thread>

using namespace mt;
using namespace mt::helpers;
using mt::test::call;
using mt::test::clean;
using mt::test::refusal;

namespace {

Zone berlin() {
    Zone zone{};
    for (DWORD index = 0; EnumDynamicTimeZoneInformation(index, &zone) == ERROR_SUCCESS; ++index)
        if (std::wstring_view(zone.TimeZoneKeyName) == L"W. Europe Standard Time") return zone;
    MT_CHECK(false);
    return zone;
}

std::string next(std::string_view start, std::string_view repeat, std::string_view after) {
    const auto zone = berlin();
    const auto time = nextTime(start, repeat, *toUnix(*readLocal(after), zone), zone);
    return time ? writeLocal(*time, zone) : "";
}

std::vector<std::string> take(Json& root, std::int64_t now, const Zone& zone) {
    root["pending"] = Json::Array{};
    takeDue(root, now, zone);
    return waitingNotice(root, now, zone).lines;
}

Json due(std::string_view kind, std::int64_t at, std::string_view text) {
    return Json::Object{{"id", text}, {"at", at}, {"kind", kind}, {"text", text}};
}

}

MT_TEST(repeats_keep_the_local_hour_through_clock_changes) {
    MT_EQ(next("2026-03-28T09:00", "daily", "2026-03-28T09:00"), "2026-03-29T09:00:00");
    MT_EQ(next("2026-10-24T09:00", "daily", "2026-10-24T09:00"), "2026-10-25T09:00:00");
    const auto zone = berlin();
    const auto before = *toUnix(*readLocal("2026-03-28T09:00"), zone), after = *toUnix(*readLocal("2026-03-29T09:00"), zone);
    MT_EQ(after - before, 23 * 3600);
    MT_EQ(*toUnix(*readLocal("2026-01-01T01:00"), zone), 1767225600);
    const auto skipped = next("2026-03-20T02:30", "daily", "2026-03-28T12:00");
    MT_CHECK(skipped.starts_with("2026-03-29T"));
    MT_EQ(next("2026-03-20T02:30", "daily", "2026-03-29T12:00"), "2026-03-30T02:30:00");
}

MT_TEST(repeats_follow_the_calendar) {
    MT_EQ(next("2026-01-31T08:00", "monthly", "2026-01-31T08:00"), "2026-02-28T08:00:00");
    MT_EQ(next("2026-01-31T08:00", "monthly", "2026-02-28T08:00"), "2026-03-31T08:00:00");
    MT_EQ(next("2024-02-29T08:00", "yearly", "2024-03-01T00:00"), "2025-02-28T08:00:00");
    MT_EQ(next("2024-02-29T08:00", "yearly", "2027-03-01T00:00"), "2028-02-29T08:00:00");
    MT_EQ(next("2026-12-25T18:00", "weekdays", "2026-12-25T18:00"), "2026-12-28T18:00:00");
    MT_EQ(next("2026-12-26T18:00", "weekdays", "2026-12-25T19:00"), "2026-12-28T18:00:00");
    MT_EQ(next("2020-01-01T10:00", "weekly", "2026-12-25T18:00"), "2026-12-30T10:00:00");
    MT_EQ(next("2030-01-01T10:00", "daily", "2026-12-25T18:00"), "2030-01-01T10:00:00");
    MT_EQ(next("2026-12-25T18:00", "none", "2026-12-25T18:00"), "");
    MT_EQ(next("2026-12-25T18:00", "often", "2026-12-25T10:00"), "");
    MT_CHECK(!readLocal("2026-02-30T10:00") && !readLocal("2026-02-20 10:00") && !readLocal("2026-02-20T24:00"));
}

MT_TEST(due_alarms_are_joined_advanced_and_marked_late) {
    const auto zone = berlin();
    const auto now = *toUnix(*readLocal("2026-12-25T18:00"), zone);
    auto daily = due("reminder", now - 3 * 86400, "water");
    daily["start"] = "2026-12-01T18:00";
    daily["repeat"] = "daily";
    Json root = Json::Object{{"alarms", Json::Array{due("reminder", now - 5, "call"), due("timer", now - 10, "tea"), due("reminder", now + 1, "later"), daily, due("timer", 0, "paused")}}};
    const auto lines = take(root, now, zone);
    MT_EQ(lines.size(), 3u);
    MT_CHECK(lines[0].starts_with("water (") && lines[0].find("22.12 18:00") != std::string::npos);
    MT_CHECK(lines[1].find("tea") != std::string::npos);
    MT_EQ(lines[2], "call");
    const auto& list = root["alarms"].asArray();
    MT_EQ(list[0]["at"].asInt(), 0);
    MT_EQ(list[2]["at"].asInt(), now + 1);
    MT_EQ(writeLocal(list[3]["at"].asInt(), zone), "2026-12-26T18:00:00");
    MT_CHECK(take(root, now, zone).empty());
}

MT_TEST(long_notices_fit_the_tray) {
    std::vector<std::string> lines(9, std::string(170, 'x'));
    MT_CHECK(joined(lines).size() < 255);
    MT_CHECK(joined({"a", "b"}) == "a\nb");
    Json root = Json::Object{{"alarms", Json::Array{due("reminder", 100, "line\nbreak " + std::string(500, 'y'))}}};
    const auto line = take(root, 101, berlin()).front();
    MT_CHECK(line.starts_with("line break") && line.size() < 100);
}

MT_TEST(pomodoro_goes_through_the_phases) {
    const auto zone = berlin();
    Json root = Json::Object{{"alarms", Json::Array{Json::Object{{"id", "pomodoro"}, {"kind", "pomodoro"}, {"at", 1000}, {"text", ""}, {"phase", "work"},
        {"finished", 0}, {"work", 25}, {"short", 5}, {"long", 15}, {"every", 2}, {"auto", true}}}}};
    auto& item = root["alarms"].asArray()[0];
    take(root, 1000, zone);
    MT_EQ(item["phase"].asString(), "short");
    MT_EQ(item["at"].asInt(), 1300);
    take(root, 1330, zone);
    MT_EQ(item["at"].asInt(), 1300 + 1500);
    take(root, 2800, zone);
    MT_EQ(item["phase"].asString(), "long");
    MT_EQ(item["finished"].asInt(), 2);
    MT_EQ(item["today"].asInt(), 2);
    const auto lines = take(root, 90000, zone);
    MT_EQ(lines.size(), 1u);
    MT_EQ(item["at"].asInt(), 0);
    MT_EQ(item["left"].asInt(), 1500);
    MT_EQ(item["phase"].asString(), "work");
}

MT_TEST(timers_live_in_the_shared_file) {
    clean();
    int signals = 0;
    coreLink() = [&](bool changed) { signals += changed; return false; };
    auto result = call("help.timer.add", Json::Object{{"text", "tea"}, {"seconds", 300}});
    MT_EQ(result["connected"].asBool(true), false);
    const auto id = result["alarms"].asArray()[0]["id"];
    MT_CHECK(std::abs(result["alarms"].asArray()[0]["at"].asInt() - unixNow() - 300) <= 1);
    result = call("help.timer.pause", Json::Object{{"id", id}});
    MT_EQ(result["alarms"].asArray()[0]["at"].asInt(), 0);
    MT_CHECK(result["alarms"].asArray()[0]["left"].asInt() >= 299);
    call("help.timer.extend", Json::Object{{"id", id}, {"seconds", 60}});
    result = call("help.timer.resume", Json::Object{{"id", id}});
    MT_CHECK(result["alarms"].asArray()[0]["at"].asInt() - unixNow() >= 358);
    MT_EQ(signals, 4);
    call("help.pomodoro.start");
    MT_EQ(call("help.pomodoro.list")["alarms"].asArray().size(), 1u);
    MT_EQ(call("help.timer.list")["alarms"].asArray().size(), 1u);
    MT_EQ(refusal("help.timer.pause", Json::Object{{"id", "pomodoro"}}), "gone");
    MT_EQ(refusal("help.timer.add", Json::Object{{"text", ""}, {"seconds", 0}}), "tools.error.input");
    MT_EQ(call("help.timer.remove", Json::Object{{"id", id}})["alarms"].asArray().size(), 0u);
    coreLink() = [](bool) { return true; };
}

MT_TEST(reminders_are_checked_and_shown_once) {
    clean();
    const auto zone = localZone();
    MT_EQ(refusal("help.reminders.save", Json::Object{{"text", "x"}, {"start", "2020-01-01T10:00"}, {"repeat", "none"}}), "passed");
    MT_EQ(refusal("help.reminders.save", Json::Object{{"text", " "}, {"start", "2090-01-01T10:00"}, {"repeat", "none"}}), "tools.error.input");
    call("help.reminders.save", Json::Object{{"text", "soon"}, {"start", writeLocal(unixNow() + 1, zone)}, {"repeat", "none"}});
    call("help.reminders.save", Json::Object{{"text", "each day"}, {"start", "2020-01-01T10:00"}, {"repeat", "daily"}});
    MT_CHECK(call("help.alarm")["message"].isNull());
    std::this_thread::sleep_for(std::chrono::milliseconds(2100));
    const auto notice = call("help.alarm");
    MT_EQ(notice["message"].asString(), "help.alarm.message");
    MT_EQ(notice["value"].asString(), "soon");
    MT_EQ(notice["action"].asString(), "help.reminders");
    MT_EQ(call("help.alarm")["value"].asString(), "soon");
    const Json shown = Json::Object{{"shown", notice["alarms"]}};
    MT_EQ(call("help.alarm", shown), Json(Json::Object{{"saved", true}}));
    MT_CHECK(call("help.alarm")["message"].isNull());
    const auto list = call("help.reminders.list")["alarms"];
    MT_EQ(list.asArray()[0]["at"].asInt(), 0);
    MT_CHECK(list.asArray()[1]["at"].asInt() > unixNow());
    const auto later = call("help.reminders.snooze", Json::Object{{"id", list.asArray()[0]["id"]}, {"minutes", 10}});
    MT_CHECK(std::abs(later["alarms"].asArray()[0]["at"].asInt() - unixNow() - 600) <= 1);
    MT_EQ(call("help.reminders.snooze", Json::Object{{"id", list.asArray()[1]["id"]}, {"minutes", 10}})["alarms"].asArray().size(), 3u);
}

MT_TEST(writers_do_not_lose_each_other) {
    clean();
    std::vector<std::jthread> threads;
    for (int i = 0; i < 6; ++i) threads.emplace_back([] {
        for (int n = 0; n < 10; ++n) call("help.timer.add", Json::Object{{"text", "t"}, {"seconds", 1000}});
    });
    threads.clear();
    MT_EQ(call("help.timer.list")["alarms"].asArray().size(), 60u);
}

MT_TEST(a_damaged_alarm_file_is_kept_and_reported_until_dismissed) {
    clean();
    MT_CHECK(writeFileAtomic(dataDir() / L"alarms.json", "{\"alarms\":["));
    MT_EQ(call("help.timer.list")["damaged"].asString(), "alarms.json.damaged");
    MT_CHECK(std::filesystem::exists(dataDir() / L"alarms.json.damaged"));
    MT_EQ(call("help.timer.add", Json::Object{{"text", ""}, {"seconds", 5}})["damaged"].asString(), "alarms.json.damaged");
    MT_EQ(call("help.reminders.list")["damaged"].asString(), "alarms.json.damaged");
    MT_CHECK(writeFileAtomic(dataDir() / L"alarms.json", "again"));
    const auto notice = call("help.alarm");
    MT_CHECK(notice["value"].asString().find("alarms.json.damaged-2") != std::string::npos);
    call("help.alarm", Json::Object{{"shown", notice["alarms"]}});
    MT_CHECK(call("help.alarm")["message"].isNull());
    MT_EQ(readFile(dataDir() / L"alarms.json.damaged").value(), "{\"alarms\":[");
    MT_EQ(readFile(dataDir() / L"alarms.json.damaged-2").value(), "again");
    MT_EQ(call("help.pomodoro.list")["damaged"].asString(), "alarms.json.damaged-2");
    MT_EQ(call("help.pomodoro.dismiss")["damaged"].asString(), "");
    MT_EQ(call("help.timer.list")["damaged"].asString(), "");
}

MT_TEST(a_notice_is_given_even_when_nothing_can_be_saved) {
    clean();
    const auto file = dataDir() / L"alarms.json";
    MT_CHECK(writeFileAtomic(file, dumpJson(Json::Object{{"alarms", Json::Array{due("timer", unixNow() - 5, "tea")}}})));
    MT_CHECK(SetFileAttributesW(file.c_str(), FILE_ATTRIBUTE_READONLY));
    const auto notice = call("help.alarm"), again = call("help.alarm");
    const auto after = call("help.alarm", Json::Object{{"shown", notice["alarms"]}});
    MT_CHECK(SetFileAttributesW(file.c_str(), FILE_ATTRIBUTE_NORMAL));
    MT_CHECK(!notice["saved"].asBool(true) && notice["value"].asString() == "tea" && notice["action"].asString() == "help.timer");
    MT_EQ(notice["alarms"], again["alarms"]);
    MT_EQ(after, Json(Json::Object{{"saved", false}}));
}

MT_TEST(a_mixed_notice_names_its_parts) {
    Json root = Json::Object{{"alarms", Json::Array{due("timer", 100, "tea"), due("reminder", 101, "call")}}};
    takeDue(root, 102, berlin());
    const auto notice = waitingNotice(root, 102, berlin());
    MT_EQ(notice.action, "help.reminders");
    MT_CHECK(notice.lines[0] != "tea" && notice.lines[0].find("tea") != std::string::npos && notice.lines[1] == "call");
}

MT_TEST(reminders_keep_their_local_time_in_another_zone_and_clock) {
    auto zone = berlin(), east = zone;
    const auto time = [&](std::string_view text, const Zone& where) { return *toUnix(*readLocal(text), where); };
    east.Bias -= 120;
    auto daily = due("reminder", 1, "daily"), once = due("reminder", 1, "once"), snoozed = due("reminder", 1, "snoozed"), timer = due("timer", time("2026-12-25T21:00", zone), "timer");
    daily["start"] = "2026-12-01T20:00";
    daily["repeat"] = "daily";
    place(daily, time("2026-12-25T20:00", zone), zone);
    place(once, time("2026-12-26T10:00", zone), zone);
    place(snoozed, time("2026-12-25T18:30", zone), zone);
    snoozed["fixed"] = true;
    Json root = Json::Object{{"alarms", Json::Array{daily, once, snoozed, timer}}};
    const auto before = root;
    const auto now = time("2026-12-25T18:00", zone);
    refreshTimes(root, now, zone);
    MT_EQ(root, before);
    refreshTimes(root, now, east);
    const auto& list = root["alarms"].asArray();
    MT_EQ(list[0]["at"].asInt(), time("2026-12-25T20:00", east));
    MT_EQ(list[1]["at"].asInt(), time("2026-12-26T10:00", east));
    MT_EQ(list[2]["at"].asInt(), snoozed["at"].asInt());
    MT_EQ(list[3]["at"].asInt(), timer["at"].asInt());
    root = before;
    place(root["alarms"].asArray()[0], time("2030-01-01T20:00", zone), zone);
    refreshTimes(root, now, zone);
    MT_EQ(root["alarms"].asArray()[0]["at"].asInt(), time("2026-12-25T20:00", zone));
    root = before;
    root["alarms"].asArray()[0]["done"] = time("2026-12-25T20:00", zone);
    place(root["alarms"].asArray()[0], time("2026-12-26T20:00", zone), zone);
    refreshTimes(root, time("2026-12-25T19:59:58", zone), zone);
    MT_EQ(root["alarms"].asArray()[0]["at"].asInt(), time("2026-12-26T20:00", zone));
}
