#include "common.h"
#include "shutdown.h"

#include "shared/win_handle.h"

#include <powrprof.h>
#include <reason.h>

#include <chrono>
#include <mutex>
#include <condition_variable>

namespace mt::system {
namespace {

constexpr std::int64_t week = 7 * 24 * 60 * 60, lateLimit = 30000;
constexpr DWORD reason = SHTDN_REASON_MAJOR_OTHER | SHTDN_REASON_MINOR_OTHER | SHTDN_REASON_FLAG_PLANNED;

std::int64_t now() { return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count(); }

void allowShutdown() {
    HANDLE raw = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &raw)) failWindows("shutdown.refused");
    const WinHandle token(raw);
    TOKEN_PRIVILEGES privileges{1, {{{}, SE_PRIVILEGE_ENABLED}}};
    if (!LookupPrivilegeValueW(nullptr, SE_SHUTDOWN_NAME, &privileges.Privileges[0].Luid) || !AdjustTokenPrivileges(raw, FALSE, &privileges, 0, nullptr, nullptr) ||
        GetLastError() != ERROR_SUCCESS) failWindows("shutdown.refused");
}

Json state(const Json&, web::Call&) {
    SYSTEM_POWER_CAPABILITIES power{};
    const bool known = GetPwrCapabilities(&power) != 0;
    return Json::Object{{"sleep", known && (power.SystemS1 || power.SystemS2 || power.SystemS3 || power.AoAc)}, {"hibernate", known && power.SystemS4 && power.HiberFilePresent},
        {"started", now() - static_cast<std::int64_t>(GetTickCount64())}};
}

Json schedule(const Json& input, web::Call&) {
    const auto& kind = input["kind"].asString();
    const auto seconds = input["seconds"].asInt(-1);
    if ((kind != "shutdown" && kind != "restart") || seconds < 10 || seconds > week || !input["force"].isBool()) throw web::ToolError("tools.error.input");
    allowShutdown();
    if (!InitiateSystemShutdownExW(nullptr, nullptr, static_cast<DWORD>(seconds), input["force"].asBool(), kind == "restart", reason)) {
        const auto code = GetLastError();
        if (code == ERROR_SHUTDOWN_IS_SCHEDULED || code == ERROR_SHUTDOWN_IN_PROGRESS) throw web::ToolError("shutdown.planned");
        failWindows("shutdown.refused", code);
    }
    return Json::Object{{"at", now() + seconds * 1000}};
}

Json cancel(const Json&, web::Call&) {
    allowShutdown();
    if (AbortSystemShutdownW(nullptr)) return Json::Object{{"cancelled", true}};
    if (const auto code = GetLastError(); code != ERROR_NO_SHUTDOWN_IN_PROGRESS) failWindows("shutdown.not_cancelled", code);
    return Json::Object{{"cancelled", false}};
}

void perform(std::string_view kind) {
    if (kind == "lock") {
        if (!LockWorkStation()) failWindows("shutdown.refused");
        return;
    }
    if (kind == "logoff") {
        if (!ExitWindowsEx(EWX_LOGOFF, reason)) failWindows("shutdown.refused");
        return;
    }
    allowShutdown();
    if (!SetSuspendState(kind == "hibernate", FALSE, FALSE)) failWindows("shutdown.refused");
}

Json hold(const Json& input, web::Call& call) {
    const auto& kind = input["kind"].asString();
    const auto deadline = input["at"].asInt();
    if ((kind != "sleep" && kind != "hibernate" && kind != "logoff" && kind != "lock") || deadline > now() + week * 1000 || deadline < now() - lateLimit) throw web::ToolError("tools.error.input");
    std::mutex mutex;
    std::condition_variable_any signal;
    std::unique_lock lock(mutex);
    for (;;) {
        web::stopIfAsked(call);
        const auto due = dueState(deadline, now());
        if (due == Due::Missed) throw web::ToolError("shutdown.missed");
        if (due == Due::Now) break;
        signal.wait_for(lock, call.stop, std::chrono::milliseconds(200), [] { return false; });
    }
    perform(kind);
    return Json::Object{};
}

}

Due dueState(std::int64_t deadline, std::int64_t moment) {
    if (moment < deadline) return Due::Wait;
    return moment - deadline > lateLimit ? Due::Missed : Due::Now;
}

void addShutdown(web::Module& module) {
    auto& operations = module.operations;
    operations["system.shutdown.state"] = state;
    operations["system.shutdown.schedule"] = schedule;
    operations["system.shutdown.cancel"] = cancel;
    operations["system.shutdown.hold"] = hold;
}

}
