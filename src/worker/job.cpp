#include "job.h"
#include "automation/automation.h"
#include "convert/tools.h"
#include "shared/i18n.h"
#include "shared/job_file.h"
#include "shared/log.h"
#include "shared/strings.h"

#include <algorithm>
#include <exception>

namespace mt::worker {

std::optional<Job> consumeJob(const std::filesystem::path& path, std::string& errorKey, const Json& settings, const RegisterActions& own) {
    const auto data = takeJobFile(path, errorKey);
    if (!data) return std::nullopt;
    errorKey = "error.worker.job_invalid";
    const auto& action = (*data)["action"].asString();
    const auto& trigger = (*data)["trigger"].asString();
    const auto& files = (*data)["files"].asArray();
    const auto options = convertOptions(settings, (*data)["params"]);
    const auto& target = options.target;
    std::optional<ToolCall> tool;
    std::shared_ptr<ActionRegistry> actions;
    if (action != "file.convert") {
        actions = std::make_shared<ActionRegistry>();
        auto& registry = *actions;
        registerTools(registry);
        if (own && isUserAction(action)) own(registry);
        const auto* known = registry.find(action);
        const auto& params = (*data)["params"];
        const bool alone = known && files.empty() && !trigger.empty() && isUserAction(action) && known->accepts == ContextKind::None;
        if (!known || (files.empty() && !alone) || (!params.isNull() && !params.isObject())) return std::nullopt;
        if (!trigger.empty() && isUserAction(action)) {
            const auto automations = loadAutomations();
            const auto command = std::ranges::find(automations.commands, action, &Command::id);
            if (command != automations.commands.end() && commandHash(*command) != (*data)["commandHash"].asString()) {
                errorKey = "auto.triggers.command_changed";
                return std::nullopt;
            }
        }
        Json merged = Json::Object{};
        if (trigger.empty()) for (const auto& [key, value] : settings["actionParams"][action].asObject()) if (!value.isNull()) merged[key] = value;
        for (const auto& [key, value] : params.asObject()) if (trigger.empty() || !value.isNull()) merged[key] = value;
        tool = ToolCall{action, std::move(merged), known->batch == "all"};
    } else if (files.empty() || target.empty() || target.size() > 8 ||
        !std::ranges::all_of(target, [](char ch) { return (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9'); }))
        return std::nullopt;
    const auto pipe = utf8ToWide((*data)["report"].asString());
    if (!pipe) return std::nullopt;
    const auto testPrefix = sessionPipeName() + L".test.";
    const auto testId = std::wstring_view(*pipe).substr(std::min(pipe->size(), testPrefix.size()));
    const bool testPipe = pipe->starts_with(testPrefix) && !testId.empty() && testId.size() <= 40 &&
        testId.find_first_not_of(L"0123456789-") == testId.npos;
    if (trigger.empty() ? (!pipe->empty() && !pipe->starts_with(reportPipePrefix)) : (*pipe != pipeName() && !testPipe))
        return std::nullopt;
    Job job{{}, tool ? std::string{} : target, *pipe, options.folder, options.rememberFormat && trigger.empty(), std::move(tool), trigger, std::move(actions)};
    job.files.reserve(files.size());
    for (const auto& item : files) {
        const auto name = utf8ToWide(item.asString());
        if (!name || name->empty() || name->find(L'\0') != std::wstring::npos) return std::nullopt;
        job.files.emplace_back(*name);
    }
    errorKey.clear();
    return job;
}

Json notification(const Snapshot& snapshot) {
    return Json::Object{
        {"titleKey", "worker.title"},
        {"bodyKey", snapshot.failed ? "worker.notify_failed" : snapshot.cancelled ? "worker.notify_cancelled" :
            snapshot.warned ? "worker.notify_warning" : "worker.notify_done"},
        {"total", snapshot.rows.size()},
        {"succeeded", snapshot.finished - snapshot.failed - snapshot.cancelled},
        {"failed", snapshot.failed},
        {"cancelled", snapshot.cancelled},
        {"warned", snapshot.warned},
        {"error", snapshot.failed > 0}
    };
}

PipeReply sendNotification(Json payload, std::wstring_view pipe) {
    payload["title"] = tr(payload["titleKey"].asString());
    payload["body"] = tr(payload["bodyKey"].asString());
    return pipeRequest("notify", payload, pipeTimeout, pipe);
}

bool announceJob(const Job& job) {
    return job.reportPipe.empty() || pipeRequest("ping",
        Json::Object{{"process", static_cast<std::int64_t>(GetCurrentProcessId())}}, pipeTimeout, job.reportPipe).ok;
}

bool reportJob(const std::wstring& pipe, const Snapshot& snapshot, std::string_view trigger) {
    if (!trigger.empty()) {
        Json::Array outputs;
        std::size_t size = 0;
        std::string lastError;
        for (const auto& row : snapshot.rows) if (!row.result.errorKey.empty()) lastError = row.result.errorKey;
        const auto report = [&](bool complete) {
            auto result = pipeRequest("trigger_result", Json::Object{{"process", GetCurrentProcessId()}, {"trigger", trigger},
                {"exitCode", snapshot.exitCode()}, {"lastError", lastError}, {"complete", complete}, {"outputs", std::move(outputs)}}, pipeTimeout, pipe);
            outputs.clear();
            size = 0;
            return result.ok;
        };
        const auto append = [&](const std::filesystem::path& path) {
            if (path.empty()) return true;
            Json value(wideToUtf8(path.native()).value_or(""));
            size += dumpJson(value).size() + 1;
            outputs.push_back(std::move(value));
            return size < pipeMaxFrame / 2 || report(false);
        };
        for (const auto& row : snapshot.rows) {
            if (!append(row.result.output)) return false;
            for (const auto& path : row.result.morePages) if (!append(path)) return false;
        }
        return report(true);
    }
    if (pipe.empty()) return true;
    auto payload = notification(snapshot);
    payload["exitCode"] = snapshot.exitCode();
    std::string detail;
    std::size_t named = 0;
    for (const auto& row : snapshot.rows) {
        const bool warned = !snapshot.failed && row.phase == Phase::Done && !row.result.warningKey.empty();
        if (row.phase != Phase::Failed && !warned) continue;
        if (++named > 10) continue;
        if (named > 1) detail += "\n";
        if (snapshot.rows.size() > 1 || !warned) detail += wideToUtf8(row.source.filename().native()).value_or("") + ": ";
        detail += fullMessage(row.result);
    }
    if (named) payload["detail"] = std::move(detail);
    return pipeRequest("notify", payload, pipeTimeout, pipe).ok;
}

std::string fullMessage(const ConvertResult& result) {
    const bool failed = !result.errorKey.empty();
    auto message = tr(failed ? result.errorKey : result.warningKey);
    const auto& detail = failed ? result.errorDetail : result.warningDetail;
    if (const auto at = message.find("%1"); at != std::string::npos) message.replace(at, 2, detail);
    else if (!detail.empty()) message += " (" + detail + ")";
    return message;
}

bool canExit(const Snapshot& snapshot, const WindowState& window) {
    if (!snapshot.complete()) return false;
    if (window.unavailable) return true;
    if (snapshot.needsAttention()) return window.created && !window.visible;
    if (snapshot.warned && !window.created) return false;
    return !window.visible || window.delayPassed;
}

Batch::Batch(Job job, std::wstring configuredEngine, const RegisterActions& own)
    : target_(std::move(job.target)), folder_(std::move(job.folder)), rememberFormat_(job.rememberFormat),
      tool_(std::move(job.tool)), askPasswords_(job.reportPipe.empty()), configuredEngine_(std::move(configuredEngine)) {
    if (job.actions) actions_ = std::move(*job.actions);
    else if (tool_) {
        registerTools(actions_);
        if (own && isUserAction(tool_->action)) own(actions_);
    }
    if (tool_ && job.files.empty()) rows_.emplace_back();
    rows_.reserve(job.files.size());
    for (auto& path : job.files) {
        if (tool_ && tool_->together && !rows_.empty()) {
            rows_.front().others.push_back(std::move(path));
            continue;
        }
        Row row;
        row.source = std::move(path);
        rows_.push_back(std::move(row));
    }
    thread_ = std::jthread([this](std::stop_token stop) { run(stop); });
}

Batch::~Batch() {
    thread_.request_stop();
    std::lock_guard lock(mutex_);
    current_.request_stop();
}

Snapshot Batch::snapshot() const {
    std::lock_guard lock(mutex_);
    Snapshot result{rows_};
    result.revision = revision_;
    for (const auto& row : rows_) {
        if (row.phase == Phase::Failed) ++result.failed;
        if (row.phase == Phase::Cancelled) ++result.cancelled;
        if (row.phase == Phase::Done && !row.result.warningKey.empty()) ++result.warned;
        if (row.phase == Phase::Done || row.phase == Phase::Failed || row.phase == Phase::Cancelled) ++result.finished;
    }
    return result;
}

void Batch::cancel(std::size_t index) {
    std::lock_guard lock(mutex_);
    auto& row = rows_.at(index);
    if (row.phase == Phase::Running) current_.request_stop();
    else if (row.phase == Phase::Queued) row.phase = Phase::Cancelled;
}

void Batch::retry(std::size_t index) {
    std::lock_guard lock(mutex_);
    auto& row = rows_.at(index);
    if (row.phase != Phase::Failed && row.phase != Phase::Cancelled) return;
    ++revision_;
    row.phase = Phase::Queued;
    row.result = {};
    row.progress = {};
    row.outputBytes.reset();
    changed_.notify_one();
}

void Batch::showProgress(Row& row, ConvertProgress progress) {
    std::lock_guard guard(mutex_);
    row.progress = progress;
}

ConvertResult Batch::convertRow(Row& row, std::stop_token token) {
    const auto from = detectFormat(row.source);
    {
        std::lock_guard guard(mutex_);
        row.from = from;
    }
    const bool choosing = needsFfmpeg(from, target_) && (!engine_ || engine_->path.empty());
    if (choosing) engine_ = chooseFfmpeg(configuredEngine_);
    auto result = convertFile(row.source, target_, engine_ ? engine_->path : std::filesystem::path{}, token,
        [&](ConvertProgress progress) { showProgress(row, progress); }, folder_);
    if (rememberFormat_ && !result.cancelled && result.errorKey.empty() && !rememberTarget(from, target_))
        logEvent("worker.remember_failed", 0);
    if (choosing && engine_->configuredRejected) {
        if (result.errorKey == "error.convert.engine_missing") result.errorKey = "error.convert.engine_configured";
        else if (result.errorKey.empty() && result.warningKey.empty()) result.warningKey = "worker.warning.engine";
    }
    return result;
}

ConvertResult Batch::runRow(Row& row, std::stop_token token) {
    ActionContext context;
    context.kind = row.source.empty() ? ContextKind::None : ContextKind::Files;
    if (!row.source.empty()) context.files.push_back(row.source.native());
    for (const auto& path : row.others) context.files.push_back(path.native());
    context.stop = token;
    context.outputDirectory = folder_.value_or(std::filesystem::path{});
    context.progress = [this, &row](const ActionProgress& progress) {
        showProgress(row, {progress.fraction, progress.secondsRemaining});
    };
    auto done = actions_.run(tool_->action, context, tool_->params);
    ConvertResult result;
    result.cancelled = done.cancelled || token.stop_requested();
    if (!done.ok && !result.cancelled) result.errorKey = done.errorKey.empty() ? "error.convert.unexpected" : std::move(done.errorKey);
    result.errorDetail = std::move(done.errorDetail);
    if (!done.outputs.empty()) {
        result.output = std::move(done.outputs.front());
        result.morePages.assign(std::make_move_iterator(done.outputs.begin() + 1), std::make_move_iterator(done.outputs.end()));
    }
    if (!done.notices.empty()) {
        result.warningKey = std::move(done.notices.front().key);
        result.warningDetail = std::move(done.notices.front().detail);
    }
    return result;
}

void Batch::run(std::stop_token stop) {
    removeAbandonedTempFiles();
    for (;;) {
        std::unique_lock lock(mutex_);
        auto queued = rows_.end();
        if (!changed_.wait(lock, stop, [&] {
            queued = std::ranges::find(rows_, Phase::Queued, &Row::phase);
            return queued != rows_.end();
        }) || stop.stop_requested()) return;
        auto& row = *queued;
        current_ = std::stop_source{};
        const auto token = current_.get_token();
        row.phase = Phase::Running;
        lock.unlock();

        ConvertResult result;
        try {
            result = tool_ ? runRow(row, token) : convertRow(row, token);
        } catch (const std::exception&) {
            result.errorKey = "error.convert.unexpected";
        }
        std::error_code fileError;
        auto bytes = result.output.empty() ? 0 : std::filesystem::file_size(extendedPath(result.output), fileError);
        for (const auto& page : result.morePages) {
            if (!fileError) bytes += std::filesystem::file_size(extendedPath(page), fileError);
        }
        const bool locked = tool_ && askPasswords_ && !isUserAction(tool_->action) && tool_->params["password"].asString().empty() &&
            (result.errorKey == "error.archive.password" || result.errorKey == "error.archive.password_or_invalid");
        if (locked) result.cancelled = true;
        lock.lock();
        row.locked = locked;
        row.phase = result.cancelled ? Phase::Cancelled : result.errorKey.empty() ? Phase::Done : Phase::Failed;
        if (row.phase == Phase::Done && !fileError) row.outputBytes = bytes;
        row.result = std::move(result);
    }
}

}

