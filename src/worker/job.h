#pragma once

#include "convert/convert.h"
#include "shared/ipc.h"

#include <condition_variable>
#include <mutex>
#include <thread>

namespace mt::worker {

inline constexpr std::wstring_view windowClass = L"MultiTool.Worker";
inline constexpr std::wstring_view controlMessage = L"MultiTool.Worker.Control";
inline constexpr auto showDelay = std::chrono::milliseconds(700);
inline constexpr auto successDelay = std::chrono::milliseconds(4000);
inline constexpr auto warningDelay = std::chrono::milliseconds(12000);
inline constexpr std::wstring_view reportPipePrefix = L"\\\\.\\pipe\\MultiTool.Job.";

struct ToolCall {
    std::string action;
    Json params;
    bool together = false;
};

struct Job {
    std::vector<std::filesystem::path> files;
    std::string target;
    std::wstring reportPipe;
    std::optional<std::filesystem::path> folder;
    bool rememberFormat = false;
    std::optional<ToolCall> tool;
    std::string trigger{};
    std::shared_ptr<ActionRegistry> actions{};
};

using RegisterActions = std::function<void(ActionRegistry&)>;

std::optional<Job> consumeJob(const std::filesystem::path& path, std::string& errorKey, const Json& settings = {}, const RegisterActions& own = {});

enum class Phase { Queued, Running, Done, Failed, Cancelled };

struct Row {
    std::filesystem::path source;
    std::vector<std::filesystem::path> others;
    std::string from;
    Phase phase = Phase::Queued;
    ConvertProgress progress;
    ConvertResult result;
    std::optional<std::uintmax_t> outputBytes;
    bool locked = false;
};

struct Snapshot {
    std::vector<Row> rows;
    std::size_t finished = 0;
    std::size_t failed = 0;
    std::size_t cancelled = 0;
    std::size_t warned = 0;
    std::size_t revision = 0;

    bool complete() const { return finished == rows.size(); }
    bool needsAttention() const { return failed != 0; }
    int exitCode() const { return failed || cancelled ? 1 : 0; }
};

struct WindowState {
    bool created = false;
    bool visible = false;
    bool unavailable = false;
    bool delayPassed = false;
};

bool canExit(const Snapshot& snapshot, const WindowState& window);
std::string fullMessage(const ConvertResult& result);

Json notification(const Snapshot& snapshot);
PipeReply sendNotification(Json payload, std::wstring_view pipe = {});
bool announceJob(const Job& job);
bool reportJob(const std::wstring& pipe, const Snapshot& snapshot, std::string_view trigger = {});

class Batch {
public:
    Batch(Job job, std::wstring configuredEngine, const RegisterActions& own = {});
    ~Batch();
    Batch(const Batch&) = delete;
    Batch& operator=(const Batch&) = delete;
    Snapshot snapshot() const;
    void cancel(std::size_t index);
    void retry(std::size_t index);

private:
    void run(std::stop_token stop);
    ConvertResult convertRow(Row& row, std::stop_token token);
    ConvertResult runRow(Row& row, std::stop_token token);
    void showProgress(Row& row, ConvertProgress progress);

    std::string target_;
    std::optional<std::filesystem::path> folder_;
    bool rememberFormat_;
    std::optional<ToolCall> tool_;
    bool askPasswords_ = false;
    ActionRegistry actions_;
    std::wstring configuredEngine_;
    std::optional<EngineChoice> engine_;
    mutable std::mutex mutex_;
    std::condition_variable_any changed_;
    std::vector<Row> rows_;
    std::stop_source current_;
    std::size_t revision_ = 0;
    std::jthread thread_;
};

}

