#include "run.h"

#include "shared/paths.h"
#include "shared/process_launch.h"
#include "shared/strings.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstring>
#include <format>
#include <memory>
#include <span>
#include <thread>

namespace mt {
namespace {

constexpr std::size_t maxCommand = 32000, maxOutput = 4 * 1024 * 1024, maxStarts = 20;
using Clock = std::chrono::steady_clock;

struct Values {
    std::wstring file, text, date, time;
};

ActionResult failed(std::string key, std::string detail = {}) { return {false, {}, std::move(key), std::move(detail)}; }

std::wstring valueOf(std::wstring_view name, const Values& values, bool& known) {
    const std::filesystem::path file(values.file);
    known = true;
    if (name == L"file") return values.file;
    if (name == L"folder") return file.parent_path().native();
    if (name == L"name") return file.filename().native();
    if (name == L"stem") return file.stem().native();
    if (name == L"ext") return file.has_extension() ? file.extension().native().substr(1) : std::wstring{};
    if (name == L"text") return values.text;
    if (name == L"date") return values.date;
    if (name == L"time") return values.time;
    known = false;
    return {};
}

std::wstring expand(std::wstring_view pattern, const Values& values) {
    std::wstring result;
    for (std::size_t at = 0; at < pattern.size();) {
        const auto open = pattern.find(L'{', at);
        if (open == pattern.npos) return result.append(pattern.substr(at));
        result.append(pattern.substr(at, open - at));
        const auto close = pattern.find(L'}', open);
        bool known = false;
        const auto value = close == pattern.npos ? std::wstring{} : valueOf(pattern.substr(open + 1, close - open - 1), values, known);
        if (known) result += value;
        else result += L'{';
        at = known ? close + 1 : open + 1;
    }
    return result;
}

std::string readable(const std::string& bytes) {
    if (utf8ToWide(bytes)) return bytes;
    const auto size = static_cast<int>(bytes.size());
    std::wstring wide(static_cast<std::size_t>(MultiByteToWideChar(CP_OEMCP, 0, bytes.data(), size, nullptr, 0)), L'\0');
    MultiByteToWideChar(CP_OEMCP, 0, bytes.data(), size, wide.data(), static_cast<int>(wide.size()));
    return wideToUtf8(wide).value_or("");
}

std::string trimmed(std::string text) {
    while (!text.empty() && (text.back() == '\n' || text.back() == '\r')) text.pop_back();
    return text;
}

std::string tail(const std::string& text) {
    auto wide = utf8ToWide(trimmed(text)).value_or(L"");
    if (wide.size() > 300) wide = L"…" + wide.substr(wide.size() - 300);
    return wideToUtf8(wide).value_or("");
}

struct Handles {
    std::vector<std::byte> storage;
    LPPROC_THREAD_ATTRIBUTE_LIST list = nullptr;

    bool open(std::span<HANDLE> inherited, std::span<HANDLE> jobs) {
        SIZE_T size = 0;
        InitializeProcThreadAttributeList(nullptr, 2, 0, &size);
        storage.resize(size);
        auto* buffer = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage.data());
        if (!InitializeProcThreadAttributeList(buffer, 2, 0, &size)) return false;
        list = buffer;
        return UpdateProcThreadAttribute(list, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, inherited.data(), inherited.size_bytes(), nullptr, nullptr) &&
            UpdateProcThreadAttribute(list, 0, PROC_THREAD_ATTRIBUTE_JOB_LIST, jobs.data(), jobs.size_bytes(), nullptr, nullptr);
    }
    ~Handles() { if (list) DeleteProcThreadAttributeList(list); }
};

bool makePipe(WinHandle& mine, WinHandle& theirs, bool reading) {
    SECURITY_ATTRIBUTES inherit{sizeof(inherit), nullptr, TRUE};
    HANDLE read = nullptr, write = nullptr;
    if (!CreatePipe(&read, &write, &inherit, 65536)) return false;
    mine = WinHandle(reading ? read : write);
    theirs = WinHandle(reading ? write : read);
    return SetHandleInformation(mine.get(), HANDLE_FLAG_INHERIT, 0) != FALSE;
}

ActionResult runHidden(const Command& command, const CommandLine& line, const std::string& input, std::stop_token stop) {
    const WinHandle job(CreateJobObjectW(nullptr, nullptr));
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    WinHandle output, childOutput, feed, childInput;
    if (!job || !SetInformationJobObject(job.get(), JobObjectExtendedLimitInformation, &limits, sizeof(limits)) ||
        !makePipe(output, childOutput, true) || !makePipe(feed, childInput, false)) return failed("error.command.start", std::to_string(GetLastError()));
    std::array inherited{childInput.get(), childOutput.get()};
    std::array jobs{job.get()};
    Handles attributes;
    if (!attributes.open(inherited, jobs)) return failed("error.command.start", std::to_string(GetLastError()));
    auto text = quoteArgument(command.program);
    for (const auto& argument : line.arguments) text += L' ' + quoteArgument(argument);
    STARTUPINFOEXW startup{};
    startup.StartupInfo.cb = sizeof(startup);
    startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    startup.StartupInfo.hStdInput = childInput.get();
    startup.StartupInfo.hStdOutput = startup.StartupInfo.hStdError = childOutput.get();
    startup.lpAttributeList = attributes.list;
    PROCESS_INFORMATION started{};
    if (!CreateProcessW(command.program.c_str(), text.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW | EXTENDED_STARTUPINFO_PRESENT, nullptr,
        line.folder.empty() ? nullptr : line.folder.c_str(), &startup.StartupInfo, &started)) return failed("error.command.start", std::to_string(GetLastError()));
    const WinHandle child(started.hProcess);
    CloseHandle(started.hThread);
    childOutput.reset();
    childInput.reset();
    std::jthread writer([&feed, &input] {
        for (std::size_t at = 0; at < input.size();) {
            DWORD count = 0;
            if (!WriteFile(feed.get(), input.data() + at, static_cast<DWORD>(std::min<std::size_t>(input.size() - at, 65536)), &count, nullptr)) break;
            at += count;
        }
        feed.reset();
    });
    const auto until = Clock::now() + std::chrono::seconds(command.seconds);
    std::string collected;
    std::array<char, 16384> buffer{};
    const auto end = [&](ActionResult result) {
        TerminateJobObject(job.get(), ERROR_CANCELLED);
        return result;
    };
    for (;;) {
        if (stop.stop_requested()) return end({false, {}, {}, {}, {}, {}, true});
        if (Clock::now() >= until) return end(failed("error.command.time", std::to_string(command.seconds)));
        const bool finished = WaitForSingleObject(child.get(), 0) == WAIT_OBJECT_0;
        DWORD available = 0;
        const bool open = PeekNamedPipe(output.get(), nullptr, 0, nullptr, &available, nullptr) != FALSE;
        if (open && available) {
            DWORD count = 0;
            if (!ReadFile(output.get(), buffer.data(), std::min<DWORD>(available, static_cast<DWORD>(buffer.size())), &count, nullptr)) break;
            if (command.result != CommandResult::None && collected.size() + count > maxOutput) return end(failed("error.command.output"));
            collected.append(buffer.data(), count);
            if (command.result == CommandResult::None && collected.size() > 65536) {
                collected.erase(0, collected.size() - 16384);
                collected.erase(0, std::min(collected.find('\n'), collected.size() - 1) + 1);
            }
            continue;
        }
        if (finished) break;
        WaitForSingleObject(child.get(), 15);
    }
    DWORD code = 0;
    GetExitCodeProcess(child.get(), &code);
    TerminateJobObject(job.get(), 0);
    auto said = readable(collected);
    if (code) return failed("error.command.code", std::to_string(static_cast<int>(code)) + (said.empty() ? "" : ": " + tail(said)));
    ActionResult result;
    result.ok = true;
    if (command.result == CommandResult::None) return result;
    if (command.result != CommandResult::Replace || !input.ends_with('\n')) said = trimmed(std::move(said));
    if (command.result == CommandResult::Notice && command.accepts == ContextKind::Files) result.notices.push_back({"automation.output", tail(said)});
    result.text = std::move(said);
    return result;
}

ActionResult runOnce(const Command& command, const ActionContext& context) {
    std::string problem;
    const auto line = commandLine(command, context, &problem);
    if (!line) return failed(problem);
    if (GetFileAttributesW(command.program.c_str()) == INVALID_FILE_ATTRIBUTES)
        return failed("error.command.missing", wideToUtf8(command.program).value_or(""));
    if (!command.window) return runHidden(command, *line, command.accepts == ContextKind::Text ? context.text : std::string{}, context.stop);
    std::string detail;
    if (!launchProcess(command.program, line->arguments, &detail, line->folder, CREATE_NEW_CONSOLE)) return failed("error.command.start", detail);
    ActionResult result;
    result.ok = true;
    return result;
}

}

std::optional<CommandLine> commandLine(const Command& command, const ActionContext& context, std::string* errorKey) {
    const auto fail = [&](std::string_view key) {
        if (errorKey) *errorKey = key;
        return std::nullopt;
    };
    SYSTEMTIME now{};
    GetLocalTime(&now);
    Values values;
    if (!context.files.empty()) values.file = context.files.front();
    const auto text = utf8ToWide(context.text);
    if (!text || text->find(L'\0') != text->npos) return fail("error.command.text");
    values.text = *text;
    values.date = std::format(L"{:04}-{:02}-{:02}", now.wYear, now.wMonth, now.wDay);
    values.time = std::format(L"{:02}-{:02}-{:02}", now.wHour, now.wMinute, now.wSecond);
    CommandLine line;
    std::size_t length = command.program.size() + 3;
    const bool shell = throughShell(command.program);
    const auto add = [&](std::wstring argument) {
        length += quoteArgument(argument).size() + 1;
        line.arguments.push_back(std::move(argument));
        return length <= maxCommand;
    };
    for (const auto& pattern : command.arguments) {
        if (pattern == "{files}") {
            for (const auto& file : context.files) {
                if (shell && file.find(L'%') != file.npos) return fail("error.command.percent");
                if (!add(file)) return fail("error.command.long");
            }
            continue;
        }
        const auto wide = utf8ToWide(pattern).value_or(L"");
        auto argument = expand(wide, values);
        if (shell && argument != wide && values.file.find(L'%') != values.file.npos) return fail("error.command.percent");
        if (!add(std::move(argument))) return fail("error.command.long");
    }
    line.folder = !command.folder.empty() ? std::filesystem::path(command.folder)
        : !context.files.empty() ? std::filesystem::path(context.files.front()).parent_path() : std::filesystem::path(command.program).parent_path();
    return line;
}

bool copyAnswer(std::string_view text) {
    const auto wide = utf8ToWide(text);
    if (!wide) return false;
    const auto bytes = (wide->size() + 1) * sizeof(wchar_t);
    const std::unique_ptr<HWND__, decltype(&DestroyWindow)> owner(CreateWindowExW(0, L"STATIC", nullptr, 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, nullptr, nullptr), DestroyWindow);
    for (int attempt = 0; owner && attempt < 20; ++attempt) {
        if (!OpenClipboard(owner.get())) {
            Sleep(25);
            continue;
        }
        const auto memory = GlobalAlloc(GMEM_MOVEABLE, bytes);
        void* target = memory ? GlobalLock(memory) : nullptr;
        if (target) {
            std::memcpy(target, wide->c_str(), bytes);
            GlobalUnlock(memory);
        }
        const bool done = target && EmptyClipboard() && SetClipboardData(CF_UNICODETEXT, memory);
        if (!done && memory) GlobalFree(memory);
        CloseClipboard();
        return done;
    }
    return false;
}

ActionResult runCommand(const Command& command, const ActionContext& context) {
    if (command.accepts != ContextKind::Files || command.together) return runOnce(command, context);
    if (command.window && context.files.size() > maxStarts) return failed("error.command.many", std::to_string(maxStarts));
    ActionResult all;
    for (const auto& file : context.files) {
        auto one = context;
        one.files = {file};
        auto done = runOnce(command, one);
        if (!done.ok) return done;
        if (!all.text.empty() && !done.text.empty()) all.text += "\r\n";
        all.text += done.text;
        std::ranges::move(done.notices, std::back_inserter(all.notices));
    }
    all.ok = true;
    return all;
}

}
