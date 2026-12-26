#include "internal.h"

#include <algorithm>
#include <array>
#include <limits>

namespace mt::archive::detail {
namespace {

fs::path shortened(const fs::path& path) {
    std::wstring name(32768, L'\0');
    const auto size = GetShortPathNameW(formats::longPath(path).c_str(), name.data(), static_cast<DWORD>(name.size()));
    if (!size || size >= name.size()) return path;
    name.resize(size);
    if (name.starts_with(L"\\\\?\\UNC\\")) name.replace(0, 8, L"\\\\");
    else if (name.starts_with(L"\\\\?\\")) name.erase(0, 4);
    return name;
}

void appendArgument(std::wstring& command, std::wstring_view argument) {
    if (argument.find(L'\0') != std::wstring_view::npos) fail("engine");
    command += L'"';
    std::size_t slashes = 0;
    for (const auto ch : argument) {
        if (ch == L'\\') {
            ++slashes;
            continue;
        }
        command.append(ch == L'"' ? slashes * 2 + 1 : slashes, L'\\');
        slashes = 0;
        command += ch;
    }
    command.append(slashes * 2, L'\\');
    command += L'"';
}

[[noreturn]] void processError() {
    fail("engine", std::to_string(GetLastError()));
}

struct ProcessAttributes {
    std::vector<std::byte> storage;
    LPPROC_THREAD_ATTRIBUTE_LIST list = nullptr;

    ProcessAttributes() {
        SIZE_T bytes = 0;
        InitializeProcThreadAttributeList(nullptr, 2, 0, &bytes);
        storage.resize(bytes);
        auto* buffer = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage.data());
        if (!InitializeProcThreadAttributeList(buffer, 2, 0, &bytes)) processError();
        list = buffer;
    }
    ~ProcessAttributes() { DeleteProcThreadAttributeList(list); }
};

void pipe(WinHandle& read, WinHandle& write, SECURITY_ATTRIBUTES& security) {
    HANDLE input = nullptr;
    HANDLE output = nullptr;
    if (!CreatePipe(&input, &output, &security, 4096)) processError();
    read.reset(input);
    write.reset(output);
}

}

fs::path systemTar() {
    std::array<wchar_t, MAX_PATH> buffer{};
    const auto length = GetSystemDirectoryW(buffer.data(), static_cast<UINT>(buffer.size()));
    if (!length || length >= buffer.size()) fail("engine");
    auto tar = fs::path(buffer.data()) / L"tar.exe";
    if (!isRegularFile(tar)) fail("engine_missing");
    return tar;
}

Process::Process(const fs::path& executable, const std::vector<std::wstring>& args, const fs::path& directory,
    std::string_view input, const Options& options, WatchProcess watch)
    : options_(options), watch_(std::move(watch)), polled_(std::chrono::steady_clock::now()), active_(polled_),
      suppliedPassword_(!input.empty()) {
    checkStop(options_);
    if (!executable.is_absolute() || !isRegularFile(executable)) fail("engine_missing");
    if (input.size() > 4096 || input.find('\0') != input.npos) fail("password_format");

    std::wstring command;
    appendArgument(command, executable.native());
    for (const auto& arg : args) {
        command += L' ';
        appendArgument(command, arg);
    }
    if (command.size() >= 32767) fail("limit");

    job_.reset(CreateJobObjectW(nullptr, nullptr));
    if (!job_) processError();
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags =
        JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE | JOB_OBJECT_LIMIT_JOB_MEMORY | JOB_OBJECT_LIMIT_ACTIVE_PROCESS;
    limits.BasicLimitInformation.ActiveProcessLimit = 1;
    limits.JobMemoryLimit = 1ull << 30;
    if (!SetInformationJobObject(job_.get(), JobObjectExtendedLimitInformation, &limits, sizeof(limits))) processError();

    SECURITY_ATTRIBUTES inheritable{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
    WinHandle stdoutWrite, stdinRead, stdinWrite;
    pipe(output_, stdoutWrite, inheritable);
    pipe(stdinRead, stdinWrite, inheritable);
    if (!SetHandleInformation(output_.get(), HANDLE_FLAG_INHERIT, 0)) processError();
    if (suppliedPassword_) {
        DWORD count = 0;
        if (!WriteFile(stdinWrite.get(), input.data(), static_cast<DWORD>(input.size()), &count, nullptr) ||
            count != input.size() || !WriteFile(stdinWrite.get(), "\n", 1, &count, nullptr) || count != 1) processError();
    }
    stdinWrite.reset();
    const WinHandle discarded(CreateFileW(L"NUL", GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
        &inheritable, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
    if (!discarded) processError();

    ProcessAttributes attributes;
    HANDLE handles[]{stdinRead.get(), stdoutWrite.get(), discarded.get()};
    HANDLE jobs[]{job_.get()};
    if (!UpdateProcThreadAttribute(attributes.list, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, handles, sizeof(handles), nullptr, nullptr) ||
        !UpdateProcThreadAttribute(attributes.list, 0, PROC_THREAD_ATTRIBUTE_JOB_LIST, jobs, sizeof(jobs), nullptr, nullptr))
        processError();

    auto working = directory.empty() ? executable.parent_path() : directory;
    if (working.native().size() > MAX_PATH - 3) working = shortened(working);
    if (working.native().size() > MAX_PATH - 3) fail("long_path");
    STARTUPINFOEXW startup{};
    startup.StartupInfo.cb = sizeof(startup);
    startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    startup.StartupInfo.wShowWindow = SW_HIDE;
    startup.StartupInfo.hStdInput = stdinRead.get();
    startup.StartupInfo.hStdOutput = stdoutWrite.get();
    startup.StartupInfo.hStdError = discarded.get();
    startup.lpAttributeList = attributes.list;
    PROCESS_INFORMATION process{};
    if (!CreateProcessW(executable.c_str(), command.data(), nullptr, nullptr, TRUE,
        EXTENDED_STARTUPINFO_PRESENT | CREATE_NO_WINDOW | BELOW_NORMAL_PRIORITY_CLASS,
        nullptr, working.c_str(), &startup.StartupInfo, &process)) processError();
    child_.reset(process.hProcess);
    CloseHandle(process.hThread);
}

Process::~Process() {
    job_.reset();
    if (child_ && !ended_) WaitForSingleObject(child_.get(), 5000);
}

void Process::tick() {
    checkStop(options_);
    const auto now = std::chrono::steady_clock::now();
    if (now - polled_ < std::chrono::milliseconds(250)) return;
    polled_ = now;
    IO_COUNTERS counters{};
    if (!GetProcessIoCounters(child_.get(), &counters)) processError();
    const auto transferred = counters.ReadTransferCount + counters.WriteTransferCount;
    if (transferred != transferred_) {
        transferred_ = transferred;
        active_ = now;
    }
    if (watch_) watch_();
    if (now - active_ >= options_.stall) fail("timeout");
}

Result<std::size_t> Process::read(std::span<std::uint8_t> bytes) {
    return guard([&]() -> std::size_t {
        if (ended_ || bytes.empty()) return 0;
        bool exited = false;
        for (;;) {
            tick();
            DWORD available = 0;
            if (!PeekNamedPipe(output_.get(), nullptr, 0, nullptr, &available, nullptr) && GetLastError() != ERROR_BROKEN_PIPE)
                processError();
            if (available) {
                const auto wanted = static_cast<DWORD>(std::min<std::size_t>(available, bytes.size()));
                DWORD read = 0;
                if (!ReadFile(output_.get(), bytes.data(), wanted, &read, nullptr)) processError();
                active_ = std::chrono::steady_clock::now();
                return read;
            }
            if (exited) break;
            const auto status = WaitForSingleObject(child_.get(), 15);
            if (status != WAIT_TIMEOUT && status != WAIT_OBJECT_0) processError();
            exited = status == WAIT_OBJECT_0;
        }
        DWORD code = 0;
        if (!GetExitCodeProcess(child_.get(), &code)) processError();
        ended_ = true;
        if (code) fail(suppliedPassword_ ? "password_or_invalid" : "engine_failed", std::to_string(code));
        if (watch_) watch_();
        return 0;
    });
}

void Process::finish() {
    std::array<std::uint8_t, 8192> buffer{};
    std::size_t total = 0;
    while (const auto count = readSome(*this, buffer)) {
        total += count;
        if (total > metadataLimit) fail("limit");
    }
}

WatchProcess watchOutput(const fs::path& directory, const fs::path& base, bool split, const Options& options) {
    return [directory, base, split, &options] {
        std::uint64_t total = 0;
        std::size_t count = 0;
        for (const auto& file : fs::directory_iterator(formats::longPath(directory))) {
            checkStop(options);
            if (++count > volumeLimit || (!split && count > 1)) fail("limit");
            const auto name = file.path().filename();
            if (!isRegularFile(file.path()) || (split ? name.stem() != base || !volumeNumber(name) : name != base)) fail("invalid");
            const auto bytes = file.file_size();
            if (bytes > options.limits.maxInputBytes - total) fail("limit");
            total += bytes;
        }
        report(options, Stage::Write, total);
    };
}

WatchProcess watchTree(const fs::path& directory, std::uint64_t maxBytes, std::size_t maxCount, const Options& options) {
    return [directory, maxBytes, maxCount, &options] {
        std::uint64_t total = 0;
        std::size_t count = 0;
        std::error_code error;
        fs::recursive_directory_iterator walk(formats::longPath(directory), fs::directory_options::none, error);
        for (const fs::recursive_directory_iterator end{};!error && walk != end; walk.increment(error)) {
            checkStop(options);
            if (++count > maxCount) fail("limit");
            std::error_code fileError;
            if (!walk->is_regular_file(fileError)) continue;
            const auto bytes = walk->file_size(fileError);
            if (fileError) continue;
            if (bytes > maxBytes - total) fail("limit");
            total += bytes;
        }
        report(options, Stage::Write, total, maxBytes);
    };
}

void drain(ByteSource& source) {
    std::vector<std::uint8_t> buffer(1u << 16);
    while (readSome(source, buffer)) {
    }
}

std::uint64_t unpackedLimit(std::uint64_t packed, const Limits& limits) {
    const auto ratio = std::max<std::uint64_t>(limits.maxRatio, 1);
    const auto scaled = packed > ~std::uint64_t{0} / ratio ? ~std::uint64_t{0} : packed * ratio;
    return std::min<std::uint64_t>(limits.maxOutputBytes, std::max<std::uint64_t>(limits.ratioAllowance, scaled));
}

}
