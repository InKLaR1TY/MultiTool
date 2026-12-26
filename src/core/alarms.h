#pragma once

#include "alarm_key.h"
#include "json.h"

#include <algorithm>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace mt::core {

inline constexpr std::int64_t longestTimerSeconds = 6 * 60 * 60;
inline constexpr std::int64_t alarmRetrySeconds = 60;
inline constexpr std::int64_t longestShowRetry = 5 * 60;
inline constexpr std::int64_t longestSaveRetry = 60 * 60;

inline std::uint32_t timerDelay(std::int64_t at, std::int64_t now) {
    if (at <= now) return 10;
    const auto wait = static_cast<std::uint64_t>(at) - static_cast<std::uint64_t>(now);
    return static_cast<std::uint32_t>(std::min<std::uint64_t>(wait, longestTimerSeconds)) * 1000;
}

class AlarmPlan {
public:
    enum class Step { Wait, Read, Run };

    void clear() { *this = {}; }

    void read(const Json& root, std::string_view zone) {
        std::vector<std::string> present;
        std::int64_t next = 0;
        const auto look = [&](std::string key, const Json& time) {
            const auto at = time.asInt();
            if (at <= 0) return;
            if (std::ranges::find(shown_, key) != shown_.end()) present.push_back(std::move(key));
            else next = next ? std::min(next, at) : at;
        };
        for (const auto& alarm : root["alarms"].asArray()) look(alarmKey(alarm["id"].asString(), alarm["at"].asInt()), alarm["at"]);
        for (const auto& item : root["pending"].asArray()) look(item["key"].asString(), item["at"]);
        shown_ = std::move(present);
        next_ = next;
        unreadable_ = damaged_ = false;
        moved_ = next && root["zone"].asString() != zone;
    }

    void damaged() {
        unreadable_ = false;
        damaged_ = true;
    }

    bool unreadable() { return !std::exchange(unreadable_, true); }
    void clockMoved() { moved_ = moved_ || next_; }

    void reset() {
        tries_ = 0;
        retryAt_ = 0;
    }

    void addShown(const Json& keys) {
        for (const auto& key : keys.asArray())
            if (!key.asString().empty() && std::ranges::find(shown_, key.asString()) == shown_.end()) shown_.push_back(key.asString());
    }

    bool allShown(const Json& keys) const {
        return !keys.asArray().empty() && std::ranges::all_of(keys.asArray(), [&](const Json& key) { return std::ranges::find(shown_, key.asString()) != shown_.end(); });
    }

    Step step(std::int64_t now, std::uint64_t tick) const {
        if (unreadable_) return Step::Read;
        return work(now) && (tick >= retryAt_ || fresh(now)) ? Step::Run : Step::Wait;
    }

    void launched(std::int64_t now, std::uint64_t tick) {
        if (due(now)) tried_ = next_;
        const auto longest = due(now) ? longestShowRetry : longestSaveRetry;
        retryAt_ = tick + static_cast<std::uint64_t>(std::min(alarmRetrySeconds << std::min(tries_, 6), longest)) * 1000;
        ++tries_;
    }

    std::uint32_t delay(std::int64_t now, std::uint64_t tick) const {
        if (unreadable_) return static_cast<std::uint32_t>(alarmRetrySeconds) * 1000;
        const auto later = next_ && !due(now) ? timerDelay(next_, now) : 0;
        if (!work(now)) return later;
        const auto retry = fresh(now) || tick >= retryAt_ ? 10 : static_cast<std::uint32_t>(std::max<std::uint64_t>(10, retryAt_ - tick));
        return later ? std::min(later, retry) : retry;
    }

    std::int64_t next() const { return next_; }
    int tries() const { return tries_; }

    Json::Array shown() const {
        Json::Array keys;
        for (const auto& key : shown_) keys.push_back(key);
        return keys;
    }

private:
    bool due(std::int64_t now) const { return next_ && next_ <= now; }
    bool fresh(std::int64_t now) const { return due(now) && next_ != tried_; }
    bool work(std::int64_t now) const { return due(now) || !shown_.empty() || damaged_ || moved_; }

    std::vector<std::string> shown_;
    std::int64_t next_ = 0, tried_ = 0;
    std::uint64_t retryAt_ = 0;
    int tries_ = 0;
    bool unreadable_ = false, damaged_ = false, moved_ = false;
};

}
