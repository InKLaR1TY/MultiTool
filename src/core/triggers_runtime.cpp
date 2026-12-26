#include "triggers_runtime.h"

#include "alarms.h"
#include "launch.h"
#include "triggers.h"
#include "watch.h"
#include "convert/convert.h"
#include "shared/modules.h"
#include "shared/strings.h"
#include "shared/time_zone.h"

#include <dbt.h>

#include <algorithm>
#include <array>
#include <limits>

namespace mt::core {
namespace {

using Path = std::filesystem::path;
using namespace std::chrono;

std::int64_t nowSeconds() {
    return duration_cast<seconds>(system_clock::now().time_since_epoch()).count();
}

TriggerDay dayOf(const SYSTEMTIME& time) {
    return sys_days{year(time.wYear) / month(time.wMonth) / day(time.wDay)};
}

std::optional<std::int64_t> localTime(const DYNAMIC_TIME_ZONE_INFORMATION& active, TriggerDay date, int minute) {
    const year_month_day day(date);
    const auto numericYear = static_cast<USHORT>(static_cast<int>(day.year()));
    auto zone = active;
    TIME_ZONE_INFORMATION rules{};
    if (!GetTimeZoneInformationForYear(numericYear, &zone, &rules)) return std::nullopt;
    std::optional<std::int64_t> first;
    const LONG biases[]{rules.Bias + rules.StandardBias, rules.Bias + rules.DaylightBias};
    for (const LONG bias : biases) {
        const auto at = date + minutes(minute) + minutes(bias);
        const auto utcDay = floor<days>(at);
        const year_month_day utcDate(utcDay);
        const hh_mm_ss utcTime(at - utcDay);
        SYSTEMTIME utc{};
        utc.wYear = static_cast<WORD>(static_cast<int>(utcDate.year()));
        utc.wMonth = static_cast<WORD>(static_cast<unsigned>(utcDate.month()));
        utc.wDay = static_cast<WORD>(static_cast<unsigned>(utcDate.day()));
        utc.wHour = static_cast<WORD>(utcTime.hours().count());
        utc.wMinute = static_cast<WORD>(utcTime.minutes().count());
        SYSTEMTIME local{};
        if (!SystemTimeToTzSpecificLocalTimeEx(&zone, &utc, &local) || dayOf(local) != date ||
            local.wHour * 60 + local.wMinute != minute) continue;
        const auto value = duration_cast<seconds>(at.time_since_epoch()).count();
        if (!first || value < *first) first = value;
    }
    return first;
}

std::uint64_t combine(DWORD high, DWORD low) {
    return (static_cast<std::uint64_t>(high) << 32) | low;
}

std::optional<FileProbe> probe(const Path& path, bool lock) {
    if (lock) {
        const WinHandle file(CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE,
            nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
        BY_HANDLE_FILE_INFORMATION data{};
        if (!file || !GetFileInformationByHandle(file.get(), &data) ||
            (data.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))) return std::nullopt;
        return FileProbe{{combine(data.nFileSizeHigh, data.nFileSizeLow),
            combine(data.ftLastWriteTime.dwHighDateTime, data.ftLastWriteTime.dwLowDateTime)}, true};
    }
    WIN32_FILE_ATTRIBUTE_DATA data{};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &data) ||
        (data.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))) return std::nullopt;
    return FileProbe{{combine(data.nFileSizeHigh, data.nFileSizeLow),
        combine(data.ftLastWriteTime.dwHighDateTime, data.ftLastWriteTime.dwLowDateTime)}, false};
}

struct Entry {
    Trigger trigger;
    TriggerFiles files;
    TriggerLimit limit;
    std::optional<TriggerTime> next;
    std::optional<TriggerDay> lastDay;
    std::int64_t last = 0;
    std::string error, warned;
    bool manual = false;
    bool missing = false;
    std::vector<std::pair<std::uint64_t, std::vector<Path>>> launched;
};

struct Job {
    std::string id;
    WinHandle process;
    std::vector<Path> sources;
    std::optional<Path> output;
    bool userAction;
    std::vector<Path> held;
};

struct Validation {
    const ActionInfo* action = nullptr;
    std::string error;
};

bool sameSchedule(const Trigger& a, const Trigger& b) {
    return a.kind == b.kind && a.minute == b.minute && a.days == b.days;
}

bool acceptsFolder(const Trigger& trigger, const Path& path) {
    auto root = triggerPath(trigger.path);
    if (!root.has_filename() && root != root.root_path()) root = root.parent_path();
    auto parent = triggerPath(path).parent_path();
    while (!parent.empty()) {
        if (equalsIgnoreCase(parent.native(), root.native())) return true;
        if (!trigger.subfolders || parent == parent.root_path()) break;
        parent = parent.parent_path();
    }
    return false;
}

}

struct TriggerRuntime::State {
    HWND window = nullptr;
    std::wstring pipe;
    Action action;
    Notice notice;
    bool active = false;
    Json settings;
    Automations automations;
    ActionRegistry registry;
    std::map<std::string, Entry, std::less<>> entries;
    std::unique_ptr<FolderWatch> watch;
    std::map<DWORD, Job> jobs;
    std::array<std::wstring, 26> volumes;
    bool devices = false;
    std::string zoneKey;

    void schedule(Entry& entry, std::int64_t now, bool catchUp = false) {
        DYNAMIC_TIME_ZONE_INFORMATION zone{};
        SYSTEMTIME local{};
        GetLocalTime(&local);
        entry.next.reset();
        if (GetDynamicTimeZoneInformation(&zone) == TIME_ZONE_ID_INVALID) return;
        const auto convert = [&](TriggerDay date, int minute) { return localTime(zone, date, minute); };
        const auto today = dayOf(local);
        if (catchUp) entry.next = latestTriggerTime(entry.trigger, today, now, entry.lastDay, convert);
        if (!entry.next) entry.next = nextTriggerTime(entry.trigger, today, now, entry.lastDay, convert);
    }

    void warn(Entry& entry, std::string_view error) {
        entry.error = error;
        if (entry.warned == error) return;
        entry.warned = error;
        notice(error, entry.trigger.title);
    }

    Validation validate(const Trigger& trigger) const {
        const auto& disabled = settings["disabledActions"].asArray();
        if (std::ranges::find(disabled, Json(trigger.action)) != disabled.end()) return {nullptr, "auto.triggers.disabled"};
        if (auto problem = triggerProblem(trigger, automations, registry); !problem.empty()) return {nullptr, std::move(problem)};
        return {registry.find(trigger.action), {}};
    }

    bool eligible(const Entry& entry, const Path& path) const {
        const auto* info = registry.find(entry.trigger.action);
        return triggerFileType(path, entry.trigger.types) &&
            (!info || triggerFileType(path, info->fileTypes));
    }

    void start(Entry& entry, std::vector<Path> paths, std::int64_t now) {
        if (entry.limit.paused()) return;
        const auto check = validate(entry.trigger);
        if (!check.action) {
            for (const auto& path : paths) entry.files.remove(path);
            warn(entry, check.error);
            return;
        }
        if (check.action->accepts == ContextKind::Files &&
            (paths.empty() || paths.size() < static_cast<std::size_t>(std::max(0, check.action->minItems)))) return;
        if (!entry.limit.start(GetTickCount64())) {
            warn(entry, "auto.triggers.limit");
            entry.files.clearPending();
            return;
        }
        std::string error;
        const bool takesFiles = check.action->accepts == ContextKind::Files;
        if (takesFiles || isUserAction(entry.trigger.action)) {
            if (!takesFiles) paths.clear();
            Json::Array files;
            for (const auto& path : paths) files.emplace_back(wideToUtf8(path.native()).value_or(""));
            auto process = launchWorker(Json::Object{{"action", entry.trigger.action}, {"params", entry.trigger.params},
                {"files", std::move(files)}, {"report", wideToUtf8(pipe).value_or("")},
                {"trigger", entry.trigger.id}, {"commandHash", entry.trigger.commandHash}}, &error);
            if (process) {
                const auto pid = GetProcessId(process.get());
                jobs.emplace(pid, Job{entry.trigger.id, std::move(process), std::move(paths),
                    convertOptions(settings, entry.trigger.params).folder, isUserAction(entry.trigger.action), {}});
            } else for (const auto& path : paths) entry.files.remove(path);
        } else {
            const auto result = action(entry.trigger.action, Json::Object{{"params", entry.trigger.params},
                {"trigger", entry.trigger.id}, {"commandHash", entry.trigger.commandHash}});
            if (!result.ok) error = result.error;
        }
        entry.last = now;
        if (error.empty()) entry.error.clear();
        else warn(entry, error);
    }

    void changes() {
        if (!watch) return;
        for (const auto& event : watch->take()) {
            const auto it = entries.find(event.id);
            if (it == entries.end()) continue;
            auto& entry = it->second;
            if (event.change == FolderChange::Unavailable) {
                entry.missing = true;
                entry.files = {};
                warn(entry, "auto.triggers.folder_missing");
            } else if (event.change == FolderChange::Available) {
                entry.missing = false;
                if (entry.error == "auto.triggers.folder_missing") entry.error.clear();
                if (entry.warned == "auto.triggers.folder_missing") entry.warned.clear();
            } else if (event.change == FolderChange::Removed) {
                entry.files.remove(event.path);
            } else if (!entry.limit.paused() && !entry.missing && entry.trigger.enabled) {
                const auto from = [&](const std::vector<Path>& sources) {
                    return std::ranges::any_of(sources, [&](const auto& source) { return derivedTriggerPath(source, event.path); });
                };
                std::erase_if(entry.launched, [ticks = GetTickCount64()](const auto& launch) { return launch.first < ticks; });
                const auto running = std::ranges::find_if(jobs, [&](const auto& item) {
                    return item.second.id == entry.trigger.id && from(item.second.sources);
                });
                if (running != jobs.end()) running->second.held.push_back(event.path);
                else if (std::ranges::any_of(entry.launched, [&](const auto& launch) { return from(launch.second); })) entry.files.ignore(event.path);
                else {
                    const auto attributes = GetFileAttributesW(event.path.c_str());
                    if (attributes == INVALID_FILE_ATTRIBUTES || (attributes & FILE_ATTRIBUTE_REPARSE_POINT)) continue;
                    if (!(attributes & FILE_ATTRIBUTE_DIRECTORY)) {
                        if (eligible(entry, event.path)) entry.files.add(event.path);
                    } else if (entry.trigger.subfolders) {
                        listTriggerFolder({entry.trigger.id, event.path, true}, [&](const auto&, const Path& path) {
                            if (eligible(entry, path)) entry.files.add(path);
                        });
                    }
                }
            }
        }
    }

    void reap() {
        std::erase_if(jobs, [&](const auto& running) {
            const auto& job = running.second;
            if (WaitForSingleObject(job.process.get(), 0) == WAIT_TIMEOUT) return false;
            if (const auto it = entries.find(job.id); it != entries.end()) warn(it->second, "auto.triggers.worker");
            return true;
        });
    }

    void tick(bool clockMoved) {
        KillTimer(window, timer);
        if (!active) return;
        changes();
        reap();
        UINT delay = std::numeric_limits<UINT>::max();
        const auto now = nowSeconds();
        const auto ticks = GetTickCount64();
        for (auto& [id, entry] : entries) {
            if ((!entry.trigger.enabled && !entry.manual) || entry.limit.paused()) continue;
            if (entry.trigger.kind == TriggerKind::Time) {
                if (!entry.next || (clockMoved && entry.next->seconds > now)) schedule(entry, now);
                if (!entry.next) {
                    delay = std::min(delay, 3600000U);
                    continue;
                }
                if (entry.next->seconds <= now) {
                    schedule(entry, now, true);
                    if (entry.next && missedTriggerTime(entry.next->seconds, now)) {
                        entry.lastDay = entry.next->day;
                        start(entry, {}, now);
                    }
                    schedule(entry, now);
                }
                if (entry.next && !entry.limit.paused()) delay = std::min(delay, timerDelay(entry.next->seconds, now));
            } else if (entry.trigger.kind == TriggerKind::Folder && entry.files.pending()) {
                const bool outputPending = std::ranges::any_of(jobs, [&](const auto& running) {
                    const auto& job = running.second;
                    return job.userAction || job.id == entry.trigger.id ||
                        (job.output && acceptsFolder(entry.trigger, *job.output / L"_")) ||
                        std::ranges::any_of(job.sources, [&](const auto& source) { return acceptsFolder(entry.trigger, source); });
                });
                if (!outputPending) {
                    const auto* info = registry.find(entry.trigger.action);
                    const auto minimum = info ? static_cast<std::size_t>(std::max(info->minItems, 1)) : 1;
                    auto batch = entry.files.ready(ticks, probe, minimum);
                    if (!batch.empty()) start(entry, std::move(batch), now);
                }
                if (entry.files.needsProbe() && !entry.limit.paused()) delay = std::min(delay, outputPending ? 250U : static_cast<UINT>(std::clamp<std::uint64_t>(entry.files.nextProbe() > ticks ? entry.files.nextProbe() - ticks : 0, 50, 30000)));
                if (!entry.files.pending()) entry.manual = false;
            }
        }
        if (!jobs.empty()) delay = std::min(delay, 250U);
        if (delay != std::numeric_limits<UINT>::max()) SetTimer(window, timer, delay, nullptr);
    }

    void configureWatch() {
        std::vector<FolderSpec> wanted;
        if (active) for (const auto& [id, entry] : entries) {
            const auto& trigger = entry.trigger;
            if (trigger.enabled && trigger.kind == TriggerKind::Folder && !entry.limit.paused())
                wanted.push_back({id, trigger.path, trigger.subfolders});
        }
        if (watch && watch->matches(wanted)) return;
        changes();
        watch.reset();
        if (!wanted.empty()) watch = std::make_unique<FolderWatch>(std::move(wanted), [target = window] {
            PostMessageW(target, message, 0, 0);
        }, window);
    }

    std::wstring volume(unsigned letter) {
        wchar_t root[]{static_cast<wchar_t>(L'A' + letter), L':', L'\\', L'\0'};
        wchar_t label[MAX_PATH]{};
        if (GetDriveTypeW(root) == DRIVE_REMOTE) return {};
        return GetVolumeInformationW(root, label, MAX_PATH, nullptr, nullptr, nullptr, nullptr, 0) ? label : L"";
    }
};

TriggerRuntime::TriggerRuntime() : state_(std::make_unique<State>()) {}
TriggerRuntime::~TriggerRuntime() = default;

void TriggerRuntime::configure(HWND window, bool active, const Json& settings, std::wstring_view pipe, Action action, Notice notice) {
    auto& state = *state_;
    if (!active) { stop(); return; }
    state.window = window;
    state.active = true;
    state.pipe = pipe;
    state.action = std::move(action);
    state.notice = std::move(notice);
    state.settings = settings;
    auto loaded = loadAutomations();
    state.automations.chains = std::move(loaded.chains);
    state.automations.commands = std::move(loaded.commands);
    state.registry = {};
    registerFileActions(state.registry);
    registerTriggerActions(state.registry, state.automations);
    std::erase_if(state.entries, [&](const auto& item) {
        return std::ranges::find(loaded.triggers, item.first, &Trigger::id) == loaded.triggers.end();
    });
    bool devices = false;
    for (auto& trigger : loaded.triggers) {
        auto& entry = state.entries[trigger.id];
        const auto& old = entry.trigger;
        if (!old.enabled || !trigger.enabled) {
            entry.next.reset();
            entry.files = {};
            entry.limit = {};
            entry.manual = false;
            entry.warned.clear();
        }
        if (!sameSchedule(old, trigger)) {
            entry.next.reset();
            entry.lastDay.reset();
        }
        if (old.path != trigger.path || old.subfolders != trigger.subfolders) {
            entry.files = {};
            entry.missing = false;
        }
        if (old.action != trigger.action || old.commandHash != trigger.commandHash || old.params != trigger.params || old.types != trigger.types) {
            entry.files.clearPending();
            entry.error.clear();
            entry.warned.clear();
        }
        entry.trigger = std::move(trigger);
        if (entry.trigger.enabled) {
            const auto validation = state.validate(entry.trigger);
            if (!validation.action) state.warn(entry, validation.error);
            devices = devices || entry.trigger.kind == TriggerKind::Device;
        }
    }
    if (devices && !state.devices) {
        const DWORD roots = GetLogicalDrives();
        for (unsigned letter = 0; letter < state.volumes.size(); ++letter)
            if (roots & (1UL << letter)) state.volumes[letter] = state.volume(letter);
    }
    state.devices = devices;
    state.zoneKey = zoneMark();
    state.configureWatch();
    state.tick(false);
}

void TriggerRuntime::stop() {
    auto& state = *state_;
    if (state.window) KillTimer(state.window, timer);
    state.active = false;
    state.watch.reset();
    state.devices = false;
    state.volumes = {};
    for (auto& [id, entry] : state.entries) {
        entry.next.reset();
        entry.files = {};
        entry.manual = false;
    }
}

void TriggerRuntime::tick(bool clockMoved) {
    auto& state = *state_;
    if (!state.active) return;
    if (clockMoved) state.zoneKey = zoneMark();
    state.tick(clockMoved);
}

void TriggerRuntime::zoneChanged() {
    auto& state = *state_;
    if (!state.active) return;
    const auto zone = zoneMark();
    if (std::exchange(state.zoneKey, zone) != zone) state.tick(true);
}

void TriggerRuntime::device(WPARAM event, LPARAM data) {
    auto& state = *state_;
    if (state.active && data && event == DBT_DEVICEQUERYREMOVE) {
        const auto* handle = reinterpret_cast<const DEV_BROADCAST_HANDLE*>(data);
        if (handle->dbch_devicetype == DBT_DEVTYP_HANDLE && state.watch) state.watch->release(handle->dbch_hdevnotify);
        return;
    }
    if (!state.active || !data || (event != DBT_DEVICEARRIVAL && event != DBT_DEVICEREMOVECOMPLETE)) return;
    const auto* header = reinterpret_cast<const DEV_BROADCAST_HDR*>(data);
    if (header->dbch_devicetype != DBT_DEVTYP_VOLUME || header->dbch_size < sizeof(DEV_BROADCAST_VOLUME)) return;
    const auto* change = reinterpret_cast<const DEV_BROADCAST_VOLUME*>(data);
    if (change->dbcv_flags & DBTF_NET) return;
    const bool arrive = event == DBT_DEVICEARRIVAL;
    if (arrive && state.watch) state.watch->retry();
    if (!state.devices) return;
    for (unsigned letter = 0; letter < state.volumes.size(); ++letter) {
        if (!(change->dbcv_unitmask & (1UL << letter))) continue;
        auto label = arrive ? state.volume(letter) : std::exchange(state.volumes[letter], {});
        if (arrive) state.volumes[letter] = label;
        wchar_t root[]{static_cast<wchar_t>(L'A' + letter), L':', L'\\', L'\0'};
        for (auto& [id, entry] : state.entries) {
            const auto& trigger = entry.trigger;
            if (!trigger.enabled || trigger.kind != TriggerKind::Device || trigger.arrive != arrive) continue;
            const auto expected = utf8ToWide(trigger.label).value_or(L"");
            if (!expected.empty() && !equalsIgnoreCase(expected, label)) continue;
            state.start(entry, arrive ? std::vector<Path>{root} : std::vector<Path>{}, nowSeconds());
        }
    }
    state.tick(false);
}

void TriggerRuntime::report(const Json& payload) {
    auto& state = *state_;
    const auto pid = payload["process"].asInt();
    if (!std::in_range<DWORD>(pid)) return;
    const auto job = state.jobs.find(static_cast<DWORD>(pid));
    if (job == state.jobs.end() || payload["trigger"].asString() != job->second.id) return;
    state.changes();
    for (const auto& item : payload["outputs"].asArray()) {
        const auto value = utf8ToWide(item.asString());
        if (!value) continue;
        const Path path(*value);
        for (auto& [id, entry] : state.entries) {
            if (entry.trigger.kind == TriggerKind::Folder && acceptsFolder(entry.trigger, path)) entry.files.ignore(path);
        }
    }
    if (!payload["complete"].asBool()) return;
    if (const auto it = state.entries.find(job->second.id); it != state.entries.end()) {
        const auto& error = payload["lastError"].asString();
        if (payload["exitCode"].asInt()) state.warn(it->second, error.empty() ? "auto.triggers.worker" : error);
        else {
            it->second.error.clear();
            it->second.warned.clear();
        }
        auto& entry = it->second;
        auto& done = job->second;
        const auto command = std::ranges::find(state.automations.commands, entry.trigger.action, &Command::id);
        if (command != state.automations.commands.end()) {
            for (const auto& path : done.held) entry.files.ignore(path);
            entry.launched.emplace_back(GetTickCount64() + (command->window ? 600000 : 3000), std::move(done.sources));
        } else if (state.active && entry.trigger.enabled && !entry.limit.paused()) {
            for (const auto& path : done.held) if (state.eligible(entry, path)) entry.files.add(path);
        }
    }
    state.jobs.erase(job);
}

PipeReply TriggerRuntime::request(std::string_view type, const Json& payload) {
    auto& state = *state_;
    if (type == "trigger_state") {
        Json result = Json::Object{};
        for (const auto& [id, entry] : state.entries) result[id] = Json::Object{
            {"lastStart", entry.last}, {"lastError", entry.error}, {"limited", entry.limit.paused()}};
        return {true, std::move(result), {}};
    }
    if (!state.active) return {false, {}, "auto.triggers.paused"};
    const auto it = state.entries.find(payload["id"].asString());
    if (it == state.entries.end() || it->second.trigger.kind != TriggerKind::Folder) return {false, {}, "auto.triggers.action"};
    auto& entry = it->second;
    if (entry.limit.paused()) return {false, {}, "auto.triggers.limit"};
    const auto validation = state.validate(entry.trigger);
    if (!validation.action) return {false, {}, validation.error};
    const auto& trigger = entry.trigger;
    const auto attributes = GetFileAttributesW(trigger.path.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES || !(attributes & FILE_ATTRIBUTE_DIRECTORY))
        return {false, {}, "auto.triggers.folder_missing"};
    std::size_t count = 0;
    std::vector<Path> files;
    const bool run = type == "trigger_run";
    listTriggerFolder({trigger.id, trigger.path, trigger.subfolders}, [&](const auto&, const Path& path) {
        if (!state.eligible(entry, path)) return;
        ++count;
        if (run) files.push_back(path);
    });
    if (run && (!payload["count"].isInt() || payload["count"] != Json(count)))
        return {false, {}, "auto.triggers.files_changed"};
    if (run && count) {
        for (const auto& file : files) entry.files.add(file, true);
        entry.manual = true;
        state.tick(false);
    }
    return {true, Json::Object{{"count", count}}, {}};
}

}
