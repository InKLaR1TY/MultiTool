#pragma once

#include "automation/automation.h"

#include <chrono>
#include <map>
#include <set>

namespace mt::core {

using TriggerDay = std::chrono::sys_days;
using LocalTriggerTime = std::function<std::optional<std::int64_t>(TriggerDay, int)>;

struct TriggerTime {
    TriggerDay day;
    std::int64_t seconds;
};

std::optional<TriggerTime> nextTriggerTime(const Trigger& trigger, TriggerDay today, std::int64_t now,
    std::optional<TriggerDay> last, const LocalTriggerTime& convert);
bool missedTriggerTime(std::int64_t scheduled, std::int64_t now);
std::optional<TriggerTime> latestTriggerTime(const Trigger& trigger, TriggerDay today, std::int64_t now,
    std::optional<TriggerDay> last, const LocalTriggerTime& convert);
std::filesystem::path triggerPath(const std::filesystem::path& path);
bool derivedTriggerPath(const std::filesystem::path& source, const std::filesystem::path& result);
bool triggerFileType(const std::filesystem::path& path, const std::vector<std::string>& types);

struct FileStamp {
    std::uint64_t size, written;
    bool operator==(const FileStamp&) const = default;
};

struct FileProbe {
    FileStamp stamp;
    bool readable;
};

class TriggerFiles {
public:
    using Path = std::filesystem::path;
    using Probe = std::function<std::optional<FileProbe>(const Path&, bool)>;

    bool add(const Path& path, bool manual = false);
    void remove(const Path& path);
    void ignore(const Path& path);
    void clearPending();
    std::uint64_t nextProbe() const { return next_; }
    bool pending() const { return !pending_.empty(); }
    bool needsProbe() const { return pending() && next_ != never; }
    std::vector<Path> ready(std::uint64_t now, const Probe& probe, std::size_t minimum = 1);

private:
    static constexpr std::uint64_t never = ~0ULL;
    struct Candidate {
        Path path;
        std::optional<FileStamp> stamp;
        std::uint64_t since = 0, due = 0, delay = 250;
    };
    std::map<std::wstring, Candidate> pending_;
    std::set<std::wstring> ignored_, submitted_;
    std::uint64_t next_ = never;
    std::uint64_t readySince_ = 0;
};

class TriggerLimit {
public:
    bool start(std::uint64_t now);
    bool paused() const { return paused_; }

private:
    std::vector<std::uint64_t> starts_;
    bool paused_ = false;
};

}
