#pragma once

#include "store.h"

#include <functional>
#include <optional>
#include <string>

namespace mt::helpers {

using Zone = DYNAMIC_TIME_ZONE_INFORMATION;

inline constexpr std::int64_t lateSeconds = 120;
inline constexpr std::int64_t keepSeconds = 30 * 24 * 60 * 60;
inline constexpr std::size_t alarmLimit = 500;

Zone localZone();
std::optional<SYSTEMTIME> readLocal(std::string_view text);
std::string writeLocal(std::int64_t time, const Zone& zone);
std::optional<std::int64_t> toUnix(const SYSTEMTIME& local, const Zone& zone);
std::optional<std::int64_t> nextTime(std::string_view start, std::string_view repeat, std::int64_t after, const Zone& zone);

void advancePomodoro(Json& alarm, std::int64_t now, std::string_view today, bool counted, bool running);
struct Notice {
    std::string action;
    std::vector<std::string> lines;
    Json::Array keys;
};

void place(Json& alarm, std::int64_t at, const Zone& zone);
void refreshTimes(Json& root, std::int64_t now, const Zone& zone);
void takeDue(Json& root, std::int64_t now, const Zone& zone);
void dropShown(Json& root, const Json& keys);
Notice waitingNotice(const Json& root, std::int64_t now, const Zone& zone);
std::string joined(const std::vector<std::string>& lines);

std::function<bool(bool changed)>& coreLink();

using Change = std::function<void(Store& store, const Json& input)>;
web::Operation alarmOperation(std::string kind, Change change);

}
