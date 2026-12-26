#include "alarms.h"

#include "shared/alarm_key.h"
#include "shared/i18n.h"
#include "shared/ipc.h"
#include "shared/settings.h"
#include "shared/time_zone.h"

#include <algorithm>
#include <charconv>

namespace mt::helpers {
namespace {

using namespace std::chrono;

constexpr std::wstring_view alarmFile = L"alarms.json";
constexpr std::int64_t epoch = 116444736000000000;
constexpr std::int64_t ticks = 10000000;
constexpr std::size_t shownLines = 4;
constexpr std::size_t lineLimit = 90;
constexpr std::int64_t smallStep = 60 * 60;

FILETIME fileTime(std::int64_t unix) {
    const auto value = static_cast<std::uint64_t>(unix * ticks + epoch);
    return {static_cast<DWORD>(value), static_cast<DWORD>(value >> 32)};
}

std::string filled(std::string_view key, std::string_view first, std::string_view second = {}) {
    auto text = tr(key);
    std::string result;
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '%' && i + 1 < text.size() && (text[i + 1] == '1' || text[i + 1] == '2')) result += text[++i] == '1' ? first : second;
        else result += text[i];
    }
    return result;
}

std::string shortened(std::string_view text) {
    auto line = wide(text);
    std::ranges::replace_if(line, [](wchar_t c) { return c < 32; }, L' ');
    if (line.size() > lineLimit) {
        auto end = lineLimit - 1;
        if (IS_HIGH_SURROGATE(line[end - 1])) --end;
        line = line.substr(0, end) + L"…";
    }
    return narrow(line);
}

std::string duration(std::int64_t seconds) {
    char text[32]{};
    if (seconds >= 3600) sprintf_s(text, "%lld:%02lld:%02lld", seconds / 3600, seconds / 60 % 60, seconds % 60);
    else sprintf_s(text, "%lld:%02lld", seconds / 60, seconds % 60);
    return text;
}

std::string pomodoroLine(const Json& alarm, bool running) {
    const auto& phase = alarm["phase"].asString();
    return filled("help.alarm." + phase + (running ? "" : ".wait"), std::to_string(alarm["length"].asInt() / 60));
}

struct Civil {
    sys_days day;
    int hour, minute, second;
};

Civil civil(const SYSTEMTIME& value) {
    return {sys_days(year(value.wYear) / month(value.wMonth) / day(value.wDay)), value.wHour, value.wMinute, value.wSecond};
}

SYSTEMTIME systemTime(sys_days date, const Civil& clock) {
    const year_month_day value(date);
    SYSTEMTIME result{};
    result.wYear = static_cast<WORD>(static_cast<int>(value.year()));
    result.wMonth = static_cast<WORD>(static_cast<unsigned>(value.month()));
    result.wDay = static_cast<WORD>(static_cast<unsigned>(value.day()));
    result.wHour = static_cast<WORD>(clock.hour);
    result.wMinute = static_cast<WORD>(clock.minute);
    result.wSecond = static_cast<WORD>(clock.second);
    return result;
}

sys_days addMonths(sys_days start, int count) {
    const year_month_day from(start);
    const auto target = year_month(from.year(), from.month()) + months(count);
    const auto ending = year_month_day_last(target.year(), month_day_last(target.month()));
    return sys_days(target / std::min(from.day(), ending.day()));
}

Json view(Store& store, std::string_view kind, bool connected) {
    Json::Array list;
    for (const auto& alarm : store.items()) if (alarm["kind"].asString() == kind) list.push_back(alarm);
    return Json::Object{{"alarms", std::move(list)}, {"connected", connected}, {"damaged", store.damaged()}};
}

}

Zone localZone() {
    Zone zone{};
    if (GetDynamicTimeZoneInformation(&zone) == TIME_ZONE_ID_INVALID) throw web::ToolError("tools.error.failed", "time zone");
    return zone;
}

std::optional<SYSTEMTIME> readLocal(std::string_view text) {
    if (text.size() != 16 && text.size() != 19) return std::nullopt;
    constexpr std::string_view form = "0000-00-00T00:00:00";
    for (std::size_t i = 0; i < text.size(); ++i)
        if (form[i] == '0' ? text[i] < '0' || text[i] > '9' : text[i] != form[i]) return std::nullopt;
    const auto part = [&](std::size_t from, std::size_t size) {
        int value = 0;
        std::from_chars(text.data() + from, text.data() + from + size, value);
        return static_cast<WORD>(value);
    };
    SYSTEMTIME value{};
    value.wYear = part(0, 4);
    value.wMonth = part(5, 2);
    value.wDay = part(8, 2);
    value.wHour = part(11, 2);
    value.wMinute = part(14, 2);
    value.wSecond = text.size() == 19 ? part(17, 2) : WORD{0};
    const auto date = year(value.wYear) / month(value.wMonth) / day(value.wDay);
    if (!date.ok() || value.wYear < 1970 || value.wYear > 9000 || value.wHour > 23 || value.wMinute > 59 || value.wSecond > 59) return std::nullopt;
    return value;
}

std::string writeLocal(std::int64_t time, const Zone& zone) {
    const auto file = fileTime(time);
    SYSTEMTIME utc{}, local{};
    if (!FileTimeToSystemTime(&file, &utc) || !SystemTimeToTzSpecificLocalTimeEx(&zone, &utc, &local)) return {};
    char text[32]{};
    sprintf_s(text, "%04d-%02d-%02dT%02d:%02d:%02d", local.wYear, local.wMonth, local.wDay, local.wHour, local.wMinute, local.wSecond);
    return text;
}

std::optional<std::int64_t> toUnix(const SYSTEMTIME& local, const Zone& zone) {
    SYSTEMTIME utc{};
    FILETIME file{};
    if (!TzSpecificLocalTimeToSystemTimeEx(&zone, &local, &utc) || !SystemTimeToFileTime(&utc, &file)) return std::nullopt;
    return (static_cast<std::int64_t>(file.dwHighDateTime) << 32 | file.dwLowDateTime) / ticks - epoch / ticks;
}

std::optional<std::int64_t> nextTime(std::string_view start, std::string_view repeat, std::int64_t after, const Zone& zone) {
    const auto first = readLocal(start);
    if (!first) return std::nullopt;
    const auto clock = civil(*first);
    const auto now = readLocal(writeLocal(after, zone));
    if (!now) return std::nullopt;
    const auto today = civil(*now).day;
    const int passed = static_cast<int>((today - clock.day).count());
    const auto at = [&](sys_days date) { return toUnix(systemTime(date, clock), zone); };
    if (repeat == "none") {
        const auto time = at(clock.day);
        return time && *time > after ? time : std::nullopt;
    }
    const bool weekdays = repeat == "weekdays", yearly = repeat == "yearly";
    const int step = repeat == "daily" || weekdays ? 1 : repeat == "weekly" ? 7 : 0;
    if (!step && !yearly && repeat != "monthly") return std::nullopt;
    const auto occurrence = [&](int index) { return step ? clock.day + days(index * step) : addMonths(clock.day, index * (yearly ? 12 : 1)); };
    int index = std::max(0, (step ? passed / step : passed / (yearly ? 366 : 31)) - 1);
    for (int attempts = 0; attempts < 1000; ++attempts, ++index) {
        const auto date = occurrence(index);
        if (weekdays && weekday(date).iso_encoding() > 5) continue;
        if (const auto time = at(date); time && *time > after) return time;
    }
    return std::nullopt;
}

void advancePomodoro(Json& alarm, std::int64_t now, std::string_view today, bool counted, bool running) {
    const auto minutes = [&](std::string_view name, std::int64_t fallback) { return std::clamp<std::int64_t>(alarm[name].asInt(fallback), 1, 600); };
    if (alarm["phase"].asString() == "work") {
        auto finished = alarm["finished"].asInt() + (counted ? 1 : 0);
        if (counted) {
            alarm["today"] = (alarm["day"].asString() == today ? alarm["today"].asInt() : 0) + 1;
            alarm["day"] = today;
        }
        const bool longBreak = finished > 0 && finished % std::clamp<std::int64_t>(alarm["every"].asInt(4), 1, 20) == 0;
        alarm["finished"] = finished;
        alarm["phase"] = longBreak ? "long" : "short";
    } else {
        alarm["phase"] = "work";
    }
    const auto& phase = alarm["phase"].asString();
    const auto length = (phase == "work" ? minutes("work", 25) : phase == "long" ? minutes("long", 15) : minutes("short", 5)) * 60;
    alarm["length"] = length;
    alarm["at"] = running ? now + length : 0;
    alarm["left"] = running ? 0 : length;
}

void place(Json& alarm, std::int64_t at, const Zone& zone) {
    alarm["at"] = at;
    alarm["wall"] = at > 0 ? writeLocal(at, zone) : "";
}

void refreshTimes(Json& root, std::int64_t now, const Zone& zone) {
    for (auto& alarm : root["alarms"].asArray()) {
        const auto& known = std::as_const(alarm);
        const auto old = known["at"].asInt();
        if (known["kind"].asString() != "reminder" || old <= 0 || known["fixed"].asBool()) continue;
        const auto wall = readLocal(known["wall"].asString());
        auto at = wall ? toUnix(*wall, zone).value_or(old) : old;
        if (const auto& repeat = known["repeat"].asString(); !repeat.empty() && repeat != "none") {
            const auto done = known["done"].asInt();
            const auto next = nextTime(known["start"].asString(), repeat, done > now && done - now < smallStep ? done : now, zone);
            if (next) at = std::min(at, *next);
        }
        place(alarm, at, zone);
    }
}

void takeDue(Json& root, std::int64_t now, const Zone& zone) {
    if (!root["pending"].isArray()) root["pending"] = Json::Array{};
    auto& list = root["alarms"].asArray();
    for (auto& alarm : list) {
        const auto& known = std::as_const(alarm);
        const auto at = known["at"].asInt();
        if (at <= 0 || at > now) continue;
        const auto kind = known["kind"].asString();
        auto text = shortened(known["text"].asString());
        if (kind == "pomodoro") {
            const bool running = known["auto"].asBool() && now - at <= lateSeconds;
            advancePomodoro(alarm, running ? at : now, std::string_view(writeLocal(at, zone)).substr(0, 10), true, running);
            text = pomodoroLine(alarm, running);
        } else {
            if (kind == "timer" && text.empty()) text = duration(known["length"].asInt());
            const auto& repeat = known["repeat"].asString();
            const auto next = kind == "reminder" && !repeat.empty() && repeat != "none" ?
                nextTime(known["start"].asString(), repeat, now, zone) : std::nullopt;
            place(alarm, next.value_or(0), zone);
            alarm["done"] = at;
        }
        root["pending"].asArray().push_back(Json::Object{{"key", alarmKey(known["id"].asString(), at)}, {"at", at}, {"kind", kind}, {"text", std::move(text)}});
    }
    std::erase_if(list, [&](const Json& alarm) {
        return alarm["kind"].asString() != "pomodoro" && alarm["at"].asInt() <= 0 && alarm["done"].asInt() > 0 && alarm["done"].asInt() < now - keepSeconds;
    });
}

void dropShown(Json& root, const Json& keys) {
    const auto& shown = keys.asArray();
    std::erase_if(root["pending"].asArray(), [&](const Json& item) { return std::ranges::find(shown, item["key"]) != shown.end(); });
}

Notice waitingNotice(const Json& root, std::int64_t now, const Zone& zone) {
    std::vector<const Json*> list;
    for (const auto& item : root["pending"].asArray()) list.push_back(&item);
    std::ranges::stable_sort(list, {}, [](const Json* item) { return (*item)["at"].asInt(); });
    const bool mixed = std::ranges::any_of(list, [&](const Json* item) { return (*item)["kind"] != (*list.front())["kind"]; });
    Notice notice;
    for (const auto* item : list) {
        const auto at = (*item)["at"].asInt();
        const auto& kind = (*item)["kind"].asString();
        auto text = (*item)["text"].asString();
        if (kind == "damaged") text = filled("help.alarm.damaged", text);
        else if (now - at > lateSeconds) {
            const auto time = writeLocal(at, zone);
            const auto day = time.substr(0, 10) == writeLocal(now, zone).substr(0, 10) ? "" : time.substr(8, 2) + "." + time.substr(5, 2) + " ";
            text = filled("help.alarm.late", text, day + time.substr(11, 5));
        }
        notice.lines.push_back(mixed && (kind == "timer" || kind == "pomodoro") ? filled("help.alarm." + kind, text) : std::move(text));
        notice.keys.push_back((*item)["key"]);
    }
    const auto kind = list.empty() || mixed ? std::string{} : (*list.front())["kind"].asString();
    notice.action = kind == "timer" || kind == "pomodoro" ? "help." + kind : "help.reminders";
    return notice;
}

std::string joined(const std::vector<std::string>& lines) {
    std::wstring result;
    std::size_t shown = 0;
    for (const auto& line : lines) {
        const auto next = wide(line);
        if (shown && (shown == shownLines || result.size() + next.size() > 215)) break;
        result += (shown ? L"\n" : L"") + next;
        ++shown;
    }
    if (shown < lines.size()) result += L"\n" + wide(filled("help.alarm.more", std::to_string(lines.size() - shown)));
    return narrow(result);
}

std::function<bool(bool)>& coreLink() {
    static std::function<bool(bool)> link = [](bool changed) { return pipeRequest(changed ? "alarms_changed" : "ping", Json::Object{}).ok; };
    return link;
}

web::Operation alarmOperation(std::string kind, Change change) {
    return [kind = std::move(kind), change = std::move(change)](const Json& input, web::Call&) {
        Json result;
        {
            Store store(alarmFile, "alarms");
            refreshTimes(store.root, unixNow(), localZone());
            if (change) {
                change(store, input);
                if (store.items().size() > alarmLimit) throw web::ToolError("tools.error.too_large");
                store.root["zone"] = zoneMark(localZone());
                store.save();
            }
            result = view(store, kind, true);
        }
        result["connected"] = coreLink()(static_cast<bool>(change));
        return result;
    };
}

void addAlarms(web::Module& module) {
    const auto forgive = [](Store& store, const Json&) { store.forgive(); };
    module.operations["help.timer.dismiss"] = alarmOperation("timer", forgive);
    module.operations["help.pomodoro.dismiss"] = alarmOperation("pomodoro", forgive);
    module.operations["help.reminders.dismiss"] = alarmOperation("reminder", forgive);
    module.operations["help.alarm"] = [](const Json& input, web::Call&) -> Json {
        setLanguage(Settings::load().root["language"].asString());
        const auto now = std::chrono::floor<seconds>(system_clock::now()).time_since_epoch().count();
        const auto zone = localZone();
        Store store(alarmFile, "alarms");
        const auto before = store.root;
        refreshTimes(store.root, now, zone);
        takeDue(store.root, now, zone);
        if (store.fresh) store.root["pending"].asArray().push_back(Json::Object{{"key", store.damaged()}, {"at", now}, {"kind", "damaged"}, {"text", store.damaged()}});
        dropShown(store.root, input["shown"]);
        store.root["zone"] = zoneMark(zone);
        bool saved = true;
        if (store.root != before) try { store.save(); } catch (const web::ToolError&) { saved = false; }
        const auto notice = waitingNotice(store.root, now, zone);
        if (notice.lines.empty()) return Json::Object{{"saved", saved}};
        return Json::Object{{"saved", saved}, {"message", "help.alarm.message"}, {"value", joined(notice.lines)}, {"action", notice.action}, {"alarms", notice.keys}};
    };
}

}
