#include "triggers.h"

#include "shared/strings.h"

#include <algorithm>
#include <limits>

namespace mt::core {
namespace {

std::wstring lowerWide(std::wstring value) {
    if (!value.empty() && value.size() <= std::numeric_limits<DWORD>::max())
        CharLowerBuffW(value.data(), static_cast<DWORD>(value.size()));
    return value;
}

std::wstring key(const std::filesystem::path& path) {
    return lowerWide(triggerPath(path).native());
}

}

std::optional<TriggerTime> nextTriggerTime(const Trigger& trigger, TriggerDay today, std::int64_t now,
    std::optional<TriggerDay> last, const LocalTriggerTime& convert) {
    using namespace std::chrono;
    for (auto day = today; day < today + days(14); day += days(1)) {
        if ((last && day <= *last) || std::ranges::find(trigger.days, static_cast<int>(weekday(day).iso_encoding())) == trigger.days.end()) continue;
        if (const auto at = convert(day, trigger.minute); at && *at > now) return TriggerTime{day, *at};
    }
    return std::nullopt;
}

bool missedTriggerTime(std::int64_t scheduled, std::int64_t now) {
    return now >= scheduled && now - scheduled <= 3600;
}

std::optional<TriggerTime> latestTriggerTime(const Trigger& trigger, TriggerDay today, std::int64_t now,
    std::optional<TriggerDay> last, const LocalTriggerTime& convert) {
    using namespace std::chrono;
    for (auto date : {today, today - days(1)}) {
        if ((last && date <= *last) || std::ranges::find(trigger.days, static_cast<int>(weekday(date).iso_encoding())) == trigger.days.end())
            continue;
        if (const auto at = convert(date, trigger.minute); at && missedTriggerTime(*at, now)) return TriggerTime{date, *at};
    }
    return std::nullopt;
}

std::filesystem::path triggerPath(const std::filesystem::path& path) {
    auto name = path.lexically_normal().native();
    if (name.size() > 6 && name.starts_with(L"\\\\?\\") && name[5] == L':') name.erase(0, 4);
    return name;
}

bool derivedTriggerPath(const std::filesystem::path& source, const std::filesystem::path& result) {
    const auto stem = lowerWide(source.stem().native());
    const auto name = lowerWide(result.stem().native());
    if (stem.empty()) return false;
    const auto edge = [&](std::size_t at) { return std::wstring_view(L" _-.()[]").find(name[at]) != std::wstring_view::npos; };
    for (auto at = name.find(stem); at != name.npos; at = name.find(stem, at + 1)) {
        const auto end = at + stem.size();
        if ((!at || edge(at - 1)) && (end == name.size() || edge(end))) return true;
    }
    return false;
}

bool triggerFileType(const std::filesystem::path& path, const std::vector<std::string>& types) {
    if (types.empty()) return true;
    const auto ext = wideToUtf8(path.extension().native()).value_or("");
    return !ext.empty() && std::ranges::find(types, asciiLower(std::string_view(ext).substr(1))) != types.end();
}

bool TriggerFiles::add(const Path& path, bool manual) {
    auto name = key(path);
    if (!manual && (ignored_.contains(name) || submitted_.contains(name))) return false;
    next_ = 0;
    return pending_.try_emplace(std::move(name), Candidate{path, {}, 0}).second;
}

void TriggerFiles::remove(const Path& path) {
    auto name = key(path);
    pending_.erase(name);
    ignored_.erase(name);
    submitted_.erase(name);
}

void TriggerFiles::ignore(const Path& path) {
    auto name = key(path);
    pending_.erase(name);
    ignored_.insert(std::move(name));
}

void TriggerFiles::clearPending() {
    pending_.clear();
    readySince_ = 0;
}

std::vector<TriggerFiles::Path> TriggerFiles::ready(std::uint64_t now, const Probe& probe, std::size_t minimum) {
    std::vector<Path> result;
    next_ = never;
    std::vector<decltype(pending_)::iterator> items;
    std::size_t probed = 0;
    for (auto it = pending_.begin(); it != pending_.end();) {
        auto& candidate = it->second;
        if (candidate.due > now) {
            next_ = std::min(next_, candidate.due);
            ++it;
            continue;
        }
        if (probed++ == 500) { next_ = now; break; }
        const auto file = probe(candidate.path, false);
        if (!file) {
            it = pending_.erase(it);
            continue;
        }
        if (file->stamp != candidate.stamp) {
            candidate.stamp = file->stamp;
            candidate.since = now;
            candidate.delay = 250;
        }
        if (now - candidate.since < 2000) candidate.due = std::min(now + 1000, candidate.since + 2000);
        else {
            const auto opened = probe(candidate.path, true);
            if (opened && opened->readable && opened->stamp == file->stamp) {
                items.push_back(it++);
                if (items.size() == 200) { next_ = now; break; }
                continue;
            }
            candidate.due = now + candidate.delay;
            candidate.delay = std::min<std::uint64_t>(candidate.delay * 2, 30000);
        }
        next_ = std::min(next_, candidate.due);
        ++it;
    }
    if (items.size() < minimum) {
        if (pending_.empty()) readySince_ = 0;
        return result;
    }
    if (!readySince_) readySince_ = now;
    if (items.size() < pending_.size() && items.size() < 200 && now - readySince_ < 500) {
        next_ = std::min(next_, now + 250);
        return result;
    }
    readySince_ = 0;
    for (auto it : items) {
        submitted_.insert(it->first);
        result.push_back(std::move(it->second.path));
        pending_.erase(it);
    }
    return result;
}

bool TriggerLimit::start(std::uint64_t now) {
    if (paused_) return false;
    std::erase_if(starts_, [now](auto at) { return now - at >= 600000; });
    if (starts_.size() >= 100) {
        paused_ = true;
        return false;
    }
    starts_.push_back(now);
    return true;
}

}
