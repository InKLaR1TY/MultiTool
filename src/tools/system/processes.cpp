#include "process_list.h"
#include "target.h"

#include "shared/strings.h"
#include "shared/win_handle.h"

#include <winternl.h>

#include <algorithm>
#include <array>
#include <map>
#include <mutex>

namespace mt::system {
namespace {

constexpr NTSTATUS tooSmall = static_cast<NTSTATUS>(0xC0000004L);
constexpr DWORD politeWait = 5000, forcedWait = 3000;

struct Running {
    ULONG next, threads;
    LARGE_INTEGER privateMemory;
    ULONG faults, mostThreads;
    ULONGLONG cycles;
    LARGE_INTEGER created, user, kernel;
    UNICODE_STRING image;
    LONG priority;
    HANDLE id, parent;
    ULONG handles, session;
};

std::vector<std::uint8_t> snapshot() {
    std::vector<std::uint8_t> data(1 << 20);
    for (int attempt = 0; attempt < 8; ++attempt) {
        ULONG size = 0;
        const auto status = NtQuerySystemInformation(SystemProcessInformation, data.data(), static_cast<ULONG>(data.size()), &size);
        if (NT_SUCCESS(status)) return data;
        if (status != tooSmall) break;
        data.resize(std::max<std::size_t>(size, data.size()) + (1 << 18));
    }
    throw web::ToolError("tools.error.failed", "NtQuerySystemInformation");
}

template<class Visit>
void eachProcess(Visit visit) {
    const auto data = snapshot();
    for (std::size_t offset = 0; offset + sizeof(Running) <= data.size();) {
        const auto& item = *reinterpret_cast<const Running*>(data.data() + offset);
        visit(item);
        if (!item.next) return;
        offset += item.next;
    }
}

std::wstring nameOf(const Running& item) { return item.image.Buffer ? std::wstring(item.image.Buffer, item.image.Length / sizeof(wchar_t)) : std::wstring(); }

std::string pathOf(std::uint32_t id, std::int64_t created) {
    static std::mutex mutex;
    static std::map<std::pair<std::uint32_t, std::int64_t>, std::string> known;
    const std::lock_guard lock(mutex);
    if (known.size() > 4096) known.clear();
    const auto [place, fresh] = known.try_emplace({id, created});
    if (fresh) if (const WinHandle process(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, id)); process) place->second = narrow(processPath(process.get()));
    return place->second;
}

std::map<DWORD, std::string> windowTitles() {
    std::map<DWORD, std::string> titles;
    EnumWindows([](HWND window, LPARAM data) -> BOOL {
        wchar_t text[256]{};
        DWORD process = 0;
        if (!IsWindowVisible(window) || GetWindow(window, GW_OWNER) || (GetWindowLongPtrW(window, GWL_EXSTYLE) & WS_EX_TOOLWINDOW) || !GetWindowTextW(window, text, 256)) return TRUE;
        GetWindowThreadProcessId(window, &process);
        reinterpret_cast<std::map<DWORD, std::string>*>(data)->try_emplace(process, narrow(text));
        return TRUE;
    }, reinterpret_cast<LPARAM>(&titles));
    return titles;
}

Json list(const Json&, web::Call& call) {
    const auto titles = windowTitles();
    Json::Array items;
    eachProcess([&](const Running& item) {
        web::stopIfAsked(call);
        const auto id = static_cast<std::uint32_t>(reinterpret_cast<ULONG_PTR>(item.id));
        if (!id) return;
        const auto title = titles.find(id);
        auto name = nameOf(item);
        items.emplace_back(Json::Object{{"pid", id}, {"name", narrow(name.empty() ? L"System" : name)}, {"started", std::to_string(item.created.QuadPart)}, {"cpu", (item.user.QuadPart + item.kernel.QuadPart) / 10000},
            {"memory", item.privateMemory.QuadPart}, {"path", pathOf(id, item.created.QuadPart)}, {"title", title == titles.end() ? std::string() : title->second}});
    });
    return Json::Object{{"items", std::move(items)}, {"time", static_cast<std::int64_t>(GetTickCount64())}, {"cores", static_cast<std::int64_t>(GetActiveProcessorCount(ALL_PROCESSOR_GROUPS))}};
}

bool shellProcess(DWORD process) {
    DWORD shell = 0;
    GetWindowThreadProcessId(GetShellWindow(), &shell);
    return shell && shell == process;
}

struct Closing {
    DWORD process;
    int windows = 0;
};

int askToClose(DWORD process) {
    Closing closing{process};
    EnumWindows([](HWND window, LPARAM data) -> BOOL {
        auto& target = *reinterpret_cast<Closing*>(data);
        DWORD process = 0;
        GetWindowThreadProcessId(window, &process);
        if (process == target.process && IsWindowVisible(window) && !shellWindow(window) && !GetWindow(window, GW_OWNER) && PostMessageW(window, WM_CLOSE, 0, 0)) ++target.windows;
        return TRUE;
    }, reinterpret_cast<LPARAM>(&closing));
    return closing.windows;
}

bool finished(HANDLE process, DWORD limit, const web::Call& call) {
    const auto end = GetTickCount64() + limit;
    while (WaitForSingleObject(process, 100) != WAIT_OBJECT_0) {
        web::stopIfAsked(call);
        if (GetTickCount64() > end) return false;
    }
    return true;
}

}

std::uint64_t startOf(HANDLE process) {
    FILETIME created{}, ended{}, kernel{}, user{};
    if (!GetProcessTimes(process, &created, &ended, &kernel, &user)) return 0;
    return static_cast<std::uint64_t>(created.dwHighDateTime) << 32 | created.dwLowDateTime;
}

std::string closeRefusal(const ProcessFacts& facts) {
    static constexpr std::array guarded{L"smss.exe", L"csrss.exe", L"wininit.exe", L"winlogon.exe", L"services.exe", L"lsass.exe", L"lsaiso.exe", L"dwm.exe", L"fontdrvhost.exe",
        L"system", L"registry", L"memory compression", L"secure system"};
    if (facts.own) return "tools.process.own";
    if (facts.shell) return "tools.process.shell";
    if (facts.id <= 4 || facts.critical || facts.guarded || std::ranges::any_of(guarded, [&](const wchar_t* name) { return equalsIgnoreCase(facts.name, name); })) return "tools.process.system";
    return {};
}

std::map<std::uint32_t, std::wstring> processNames() {
    std::map<std::uint32_t, std::wstring> names;
    eachProcess([&](const Running& item) { names.emplace(static_cast<std::uint32_t>(reinterpret_cast<ULONG_PTR>(item.id)), nameOf(item)); });
    return names;
}

Json closeProcess(const Json& input, web::Call& call) {
    const auto number = input["pid"].asInt();
    if (number <= 0 || number > 0xFFFFFFFFLL || !input["started"].isString() || !input["force"].isBool()) throw web::ToolError("tools.error.input");
    const auto id = static_cast<DWORD>(number);
    const bool force = input["force"].asBool();
    ProcessFacts facts{id, id == GetCurrentProcessId(), false, false, processNames()[id], shellProcess(id)};
    if (facts.name.empty() && id > 4) return Json::Object{{"closed", true}, {"windows", 0}};
    if (const auto reason = closeRefusal(facts); !reason.empty()) throw web::ToolError(reason);
    const WinHandle process(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE | (force ? PROCESS_TERMINATE : 0), FALSE, id));
    if (!process) {
        if (GetLastError() == ERROR_INVALID_PARAMETER) return Json::Object{{"closed", true}, {"windows", 0}};
        throw web::ToolError("tools.process.denied");
    }
    if (std::to_string(startOf(process.get())) != input["started"].asString()) throw web::ToolError("tools.process.gone");
    BOOL critical = FALSE;
    PROCESS_PROTECTION_LEVEL_INFORMATION protection{PROTECTION_LEVEL_NONE};
    facts.critical = IsProcessCritical(process.get(), &critical) && critical;
    facts.guarded = GetProcessInformation(process.get(), ProcessProtectionLevelInfo, &protection, sizeof(protection)) && protection.ProtectionLevel != PROTECTION_LEVEL_NONE;
    facts.own = ownProgram(processPath(process.get()));
    if (const auto reason = closeRefusal(facts); !reason.empty()) throw web::ToolError(reason);
    if (force) {
        if (!TerminateProcess(process.get(), 1) && WaitForSingleObject(process.get(), 0) != WAIT_OBJECT_0) throw web::ToolError("tools.process.denied");
        return Json::Object{{"closed", finished(process.get(), forcedWait, call)}, {"windows", 0}};
    }
    const auto windows = askToClose(id);
    return Json::Object{{"closed", windows > 0 && finished(process.get(), politeWait, call)}, {"windows", windows}};
}

void addProcesses(web::Module& module) {
    module.operations["system.processes.list"] = list;
    module.operations["system.processes.close"] = closeProcess;
}

}
