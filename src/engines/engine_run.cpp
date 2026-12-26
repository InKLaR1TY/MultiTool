#include "engine_run.h"
#include "shared/win_handle.h"

#include <algorithm>
#include <array>
#include <cstddef>

namespace mt {
namespace {

void appendArgument(std::wstring& command, std::wstring_view arg) {
    command += L'"';
    std::size_t slashes = 0;
    for (wchar_t ch : arg) {
        if (ch == L'\\') {
            ++slashes;
            continue;
        }
        if (ch == L'"') command.append(slashes + 1, L'\\');
        command.append(slashes, L'\\');
        slashes = 0;
        command += ch;
    }
    command.append(slashes * 2, L'\\');
    command += L'"';
}

struct Attributes {
    std::vector<std::byte> storage;
    LPPROC_THREAD_ATTRIBUTE_LIST list = nullptr;

    bool init() {
        SIZE_T size = 0;
        InitializeProcThreadAttributeList(nullptr, 2, 0, &size);
        storage.resize(size);
        auto* buffer = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage.data());
        if (!InitializeProcThreadAttributeList(buffer, 2, 0, &size)) return false;
        list = buffer;
        return true;
    }
    ~Attributes() { if (list) DeleteProcThreadAttributeList(list); }
};

}

ProcessResult runEngine(const std::filesystem::path& executable, const std::vector<std::wstring>& arguments,
    std::stop_token stop, std::chrono::milliseconds stall, const std::function<void(std::string_view)>& onLine,
    EnginePriority priority, const std::filesystem::path& directory, std::size_t lineLimit, EngineSigns signs) {
    if (stop.stop_requested()) return {0, {}, true};
    if (!executable.is_absolute()) return {0, "engine.path", false};

    std::wstring command;
    appendArgument(command, executable.native());
    for (const auto& arg : arguments) {
        if (arg.find(L'\0') != std::wstring::npos) return {0, "engine.argument", false};
        command += L' ';
        appendArgument(command, arg);
    }
    const auto failed = [](std::string_view operation) {
        const auto code = GetLastError();
        return ProcessResult{0, std::string(operation) + " (" + std::to_string(code) + ")", false};
    };
    const WinHandle job(CreateJobObjectW(nullptr, nullptr));
    if (!job) return failed("CreateJobObjectW");
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if (!SetInformationJobObject(job.get(), JobObjectExtendedLimitInformation, &limits, sizeof(limits)))
        return failed("SetInformationJobObject");

    SECURITY_ATTRIBUTES inherit{sizeof(inherit), nullptr, TRUE};
    HANDLE readRaw = nullptr, writeRaw = nullptr;
    if (!CreatePipe(&readRaw, &writeRaw, &inherit, 16384)) return failed("CreatePipe");
    const WinHandle read(readRaw);
    WinHandle write(writeRaw);
    if (!SetHandleInformation(read.get(), HANDLE_FLAG_INHERIT, 0)) return failed("SetHandleInformation");
    WinHandle input(CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &inherit,
        OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
    if (!input) return failed("CreateFileW");

    Attributes attributes;
    if (!attributes.init()) return failed("InitializeProcThreadAttributeList");
    HANDLE handles[] = {input.get(), write.get()};
    HANDLE jobs[] = {job.get()};
    if (!UpdateProcThreadAttribute(attributes.list, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, handles, sizeof(handles), nullptr, nullptr) ||
        !UpdateProcThreadAttribute(attributes.list, 0, PROC_THREAD_ATTRIBUTE_JOB_LIST, jobs, sizeof(jobs), nullptr, nullptr))
        return failed("UpdateProcThreadAttribute");

    STARTUPINFOEXW startup{};
    startup.StartupInfo.cb = sizeof(startup);
    startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    startup.StartupInfo.hStdInput = input.get();
    startup.StartupInfo.hStdOutput = write.get();
    startup.StartupInfo.hStdError = write.get();
    startup.lpAttributeList = attributes.list;
    PROCESS_INFORMATION process{};
    if (!CreateProcessW(executable.c_str(), command.data(), nullptr, nullptr, TRUE,
        CREATE_NO_WINDOW | EXTENDED_STARTUPINFO_PRESENT |
            (priority == EnginePriority::Background ? BELOW_NORMAL_PRIORITY_CLASS : NORMAL_PRIORITY_CLASS), nullptr, directory.empty() ? nullptr : directory.c_str(), &startup.StartupInfo, &process))
        return failed("CreateProcessW");
    const WinHandle child(process.hProcess);
    CloseHandle(process.hThread);
    write.reset();

    const auto finish = [&](ProcessResult result) {
        if (!TerminateJobObject(job.get(), ERROR_CANCELLED)) return failed("TerminateJobObject");
        if (WaitForSingleObject(child.get(), 5000) != WAIT_OBJECT_0) return failed("WaitForSingleObject");
        JOBOBJECT_BASIC_ACCOUNTING_INFORMATION left{};
        for (int i = 0; i < 200 && QueryInformationJobObject(job.get(), JobObjectBasicAccountingInformation, &left, sizeof(left), nullptr) && left.ActiveProcesses; ++i) Sleep(10);
        return result;
    };
    auto advanced = std::chrono::steady_clock::now();
    auto inspected = advanced;
    ULONGLONG seen = 0;
    const auto work = [&]() -> ULONGLONG {
        IO_COUNTERS io{};
        if (signs == EngineSigns::Reading) return GetProcessIoCounters(child.get(), &io) ? io.ReadTransferCount : 0;
        JOBOBJECT_BASIC_AND_IO_ACCOUNTING_INFORMATION all{};
        if (!QueryInformationJobObject(job.get(), JobObjectBasicAndIoAccountingInformation, &all, sizeof(all), nullptr)) return 0;
        return all.IoInfo.ReadTransferCount + all.IoInfo.WriteTransferCount + all.IoInfo.OtherTransferCount +
            static_cast<ULONGLONG>(all.BasicInfo.TotalUserTime.QuadPart) / 1'000'000;
    };
    std::string position;
    const auto deliver = [&](std::string_view text) {
        constexpr std::string_view key = "out_time_us=";
        if (text.starts_with(key) && text.substr(key.size()) != position) {
            position = text.substr(key.size());
            advanced = std::chrono::steady_clock::now();
        }
        if (onLine) onLine(text);
    };
    std::array<char, 8192> buffer{};
    std::string line;
    bool discard = false;
    for (;;) {
        if (stop.stop_requested()) return finish({0, {}, true});
        const auto now = std::chrono::steady_clock::now();
        if (now - inspected >= std::chrono::seconds(1)) {
            inspected = now;
            if (const auto done = work(); done != seen) {
                seen = done;
                advanced = now;
            }
        }
        if (now - advanced >= stall) return finish({0, "timeout", false});

        DWORD available = 0;
        if (!PeekNamedPipe(read.get(), nullptr, 0, nullptr, &available, nullptr) && GetLastError() != ERROR_BROKEN_PIPE)
            return finish(failed("PeekNamedPipe"));
        if (available) {
            DWORD count = 0;
            if (!ReadFile(read.get(), buffer.data(), std::min(available, static_cast<DWORD>(buffer.size())), &count, nullptr))
                return finish(failed("ReadFile"));
            for (DWORD i = 0; i < count; ++i) {
                const auto ch = buffer[i];
                if (ch == '\r' || ch == '\n') {
                    if (!discard && !line.empty()) deliver(line);
                    line.clear();
                    discard = false;
                } else if (!discard) {
                    if (line.size() == lineLimit) discard = true;
                    else line += ch;
                }
            }
            continue;
        }

        const DWORD wait = WaitForSingleObject(child.get(), 15);
        if (wait == WAIT_TIMEOUT) continue;
        if (wait != WAIT_OBJECT_0) return finish(failed("WaitForSingleObject"));
        if (PeekNamedPipe(read.get(), nullptr, 0, nullptr, &available, nullptr) && available) continue;
        if (!discard && !line.empty()) deliver(line);
        DWORD code = 0;
        if (!GetExitCodeProcess(child.get(), &code)) return failed("GetExitCodeProcess");
        return {code, {}, false};
    }
}

}
