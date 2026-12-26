#include "detail.h"

#include <algorithm>
#include <array>
#include <thread>

namespace mt::pdf {
namespace {

using namespace detail;
using Clock = std::chrono::steady_clock;

class Arguments {
public:
    ~Arguments() { SecureZeroMemory(buffer_.data(), size_); }
    Arguments() = default;
    Arguments(const Arguments&) = delete;
    Arguments& operator=(const Arguments&) = delete;

    void line(std::string_view argument, std::string_view prefix = {}) {
        require(argument.find_first_of("\r\n") == std::string_view::npos && argument.find('\0') == std::string_view::npos,
            "error.pdf.path");
        require(prefix.size() + argument.size() < buffer_.size() - size_, "error.pdf.limit");
        append(prefix);
        append(argument);
        buffer_[size_++] = '\n';
    }

    void password(std::string_view prefix, std::string_view value) {
        require(value.size() <= 4096 && value.find_first_of("\r\n") == std::string_view::npos &&
            value.find('\0') == std::string_view::npos, "error.pdf.password_format");
        line(value, prefix);
    }

    const char* data() const noexcept { return buffer_.data(); }
    DWORD size() const noexcept { return static_cast<DWORD>(size_); }

private:
    void append(std::string_view value) {
        std::copy(value.begin(), value.end(), buffer_.begin() + static_cast<std::ptrdiff_t>(size_));
        size_ += value.size();
    }

    std::array<char, 160 * 1024> buffer_{};
    std::size_t size_ = 0;
};

struct Pipe {
    WinHandle read;
    WinHandle write;
};

Pipe pipe(bool childReads) {
    SECURITY_ATTRIBUTES security{sizeof(security), nullptr, TRUE};
    HANDLE read = nullptr, write = nullptr;
    require(CreatePipe(&read, &write, &security, 64 * 1024), "error.pdf.qpdf_start");
    Pipe result{WinHandle(read), WinHandle(write)};
    require(SetHandleInformation(childReads ? write : read, HANDLE_FLAG_INHERIT, 0), "error.pdf.qpdf_start");
    return result;
}

class HandleList {
public:
    explicit HandleList(std::array<HANDLE, 3>& handles) {
        SIZE_T size = 0;
        InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
        require(size != 0, "error.pdf.qpdf_start");
        storage_.resize((size + sizeof(std::max_align_t) - 1) / sizeof(std::max_align_t));
        value = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage_.data());
        require(InitializeProcThreadAttributeList(value, 1, 0, &size), "error.pdf.qpdf_start");
        if (!UpdateProcThreadAttribute(value, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
            handles.data(), sizeof(handles), nullptr, nullptr)) {
            DeleteProcThreadAttributeList(value);
            fail("error.pdf.qpdf_start");
        }
    }
    ~HandleList() { DeleteProcThreadAttributeList(value); }
    HandleList(const HandleList&) = delete;
    HandleList& operator=(const HandleList&) = delete;

    LPPROC_THREAD_ATTRIBUTE_LIST value = nullptr;

private:
    std::vector<std::max_align_t> storage_;
};

class Child {
public:
    Child(const Path& program, HANDLE input, HANDLE output) : job_(CreateJobObjectW(nullptr, nullptr)) {
        require(static_cast<bool>(job_), "error.pdf.qpdf_start");
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limit{};
        limit.BasicLimitInformation.LimitFlags =
            JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE | JOB_OBJECT_LIMIT_ACTIVE_PROCESS | JOB_OBJECT_LIMIT_PROCESS_MEMORY;
        limit.BasicLimitInformation.ActiveProcessLimit = 1;
        limit.ProcessMemoryLimit = 2ull << 30;
        require(SetInformationJobObject(job_.get(), JobObjectExtendedLimitInformation, &limit, sizeof(limit)),
            "error.pdf.qpdf_start");

        SECURITY_ATTRIBUTES security{sizeof(security), nullptr, TRUE};
        WinHandle discard(CreateFileW(L"NUL", GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &security, OPEN_EXISTING, 0, nullptr));
        require(static_cast<bool>(discard), "error.pdf.qpdf_start");
        std::array<HANDLE, 3> handles{input, output, discard.get()};
        const HandleList attributes(handles);
        STARTUPINFOEXW startup{};
        startup.StartupInfo.cb = sizeof(startup);
        startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
        startup.StartupInfo.hStdInput = input;
        startup.StartupInfo.hStdOutput = output;
        startup.StartupInfo.hStdError = discard.get();
        startup.lpAttributeList = attributes.value;
        PROCESS_INFORMATION process{};
        auto command = L"\"" + program.native() + L"\" @-";
        const auto directory = program.parent_path();
        require(CreateProcessW(program.c_str(), command.data(), nullptr, nullptr, TRUE,
            EXTENDED_STARTUPINFO_PRESENT | CREATE_NO_WINDOW | CREATE_SUSPENDED, nullptr, directory.c_str(),
            &startup.StartupInfo, &process), "error.pdf.qpdf_start");
        process_.reset(process.hProcess);
        const WinHandle thread(process.hThread);
        if (!AssignProcessToJobObject(job_.get(), process_.get()) || ResumeThread(thread.get()) == static_cast<DWORD>(-1)) {
            stop();
            fail("error.pdf.qpdf_start");
        }
    }

    ~Child() { stop(); }
    Child(const Child&) = delete;
    Child& operator=(const Child&) = delete;
    HANDLE get() const noexcept { return process_.get(); }

private:
    void stop() noexcept {
        if (WaitForSingleObject(process_.get(), 0) == WAIT_TIMEOUT) {
            TerminateProcess(process_.get(), 1);
            WaitForSingleObject(process_.get(), 5000);
        }
    }
    WinHandle job_;
    WinHandle process_;
};

std::uint64_t cpuTime(HANDLE process) {
    FILETIME created{}, exited{}, kernel{}, user{};
    if (!GetProcessTimes(process, &created, &exited, &kernel, &user)) return 0;
    return (static_cast<std::uint64_t>(kernel.dwHighDateTime) << 32) + kernel.dwLowDateTime +
        (static_cast<std::uint64_t>(user.dwHighDateTime) << 32) + user.dwLowDateTime;
}

struct RunResult {
    DWORD exitCode;
    std::uint64_t bytes;
    bool tooLarge;
};

RunResult run(const Engines& engines, const Arguments& arguments, const Path& target, std::uint64_t inputSize,
    std::uint64_t outputLimit, const Control& control) {
    require(engines.qpdf.is_absolute(), "error.pdf.qpdf_missing");
    const auto program = fullPath(engines.qpdf);
    const auto flags = GetFileAttributesW(program.c_str());
    require(flags != INVALID_FILE_ATTRIBUTES && !(flags & FILE_ATTRIBUTE_DIRECTORY), "error.pdf.qpdf_missing");
    auto input = pipe(true);
    auto output = pipe(false);
    const WinHandle file(CreateFileW(target.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr));
    require(static_cast<bool>(file), "error.pdf.write");
    std::jthread feed;
    const Child child(program, input.read.get(), output.write.get());
    input.read.reset();
    output.write.reset();
    feed = std::jthread([&arguments, handle = std::move(input.write)] {
        DWORD written = 0;
        WriteFile(handle.get(), arguments.data(), arguments.size(), &written, nullptr);
    });

    std::array<char, 64 * 1024> buffer;
    std::uint64_t bytes = 0;
    std::uint64_t priorBytes = 0;
    auto lastCpu = cpuTime(child.get());
    auto lastActivity = Clock::now();
    auto lastReport = lastActivity;
    report(control, "notice.pdf.processing", 0, 1);
    for (;;) {
        check(control);
        DWORD available = 0;
        if (!PeekNamedPipe(output.read.get(), nullptr, 0, nullptr, &available, nullptr))
            require(GetLastError() == ERROR_BROKEN_PIPE, "error.pdf.qpdf");
        if (available) {
            DWORD read = 0, written = 0;
            const auto request = std::min(available, static_cast<DWORD>(buffer.size()));
            require(ReadFile(output.read.get(), buffer.data(), request, &read, nullptr) && read > 0, "error.pdf.qpdf");
            if (read > outputLimit - bytes) return {0, bytes, true};
            require(WriteFile(file.get(), buffer.data(), read, &written, nullptr) && read == written, "error.pdf.write");
            bytes += written;
        } else {
            const auto wait = WaitForSingleObject(child.get(), 25);
            require(wait == WAIT_OBJECT_0 || wait == WAIT_TIMEOUT, "error.pdf.qpdf");
            if (wait == WAIT_OBJECT_0) {
                DWORD remaining = 0;
                if (!PeekNamedPipe(output.read.get(), nullptr, 0, nullptr, &remaining, nullptr))
                    require(GetLastError() == ERROR_BROKEN_PIPE, "error.pdf.qpdf");
                if (!remaining) break;
            }
        }
        const auto now = Clock::now();
        if (now - lastReport < std::chrono::milliseconds(150)) continue;
        const auto currentCpu = cpuTime(child.get());
        if (currentCpu != lastCpu || priorBytes != bytes) lastActivity = now;
        lastCpu = currentCpu;
        priorBytes = bytes;
        lastReport = now;
        if (now - lastActivity >= std::chrono::minutes(2)) fail("error.pdf.timeout");
        const auto total = static_cast<std::size_t>(inputSize);
        report(control, "notice.pdf.processing", std::min(static_cast<std::size_t>(bytes), total - 1), total);
    }
    DWORD code = 0;
    require(GetExitCodeProcess(child.get(), &code), "error.pdf.qpdf");
    check(control);
    return {code, bytes, false};
}

template<class Options>
Files rewrite(const Engines& engines, const Path& source, const Path& output, const Control& control,
    Options options, bool shrink = false) noexcept {
    return guarded<Paths>(control, [&](Files& result) {
        const auto input = openInput(source);
        const auto size = fileSize(input.get());
        Outputs outputs(output.parent_path());
        const auto path = outputs.add(output.filename());
        Arguments arguments;
        options(arguments);
        arguments.line(utf8(fullPath(source).native()));
        arguments.line("-");
        const auto status = run(engines, arguments, path, size, shrink ? size : maxOutput, control);
        if (status.tooLarge && shrink) {
            require(DeleteFileW(path.c_str()), "error.pdf.write");
            copyInput(input.get(), path, control);
            result.notices.push_back("notice.pdf.original_size");
        } else {
            require(!status.tooLarge, "error.pdf.limit");
            require((status.exitCode == 0 || status.exitCode == 3) && status.bytes > 5, "error.pdf.qpdf");
            if (status.exitCode == 3) result.notices.push_back("notice.pdf.qpdf_warnings");
        }
        report(control, "notice.pdf.processing", 1, 1);
        result.value = outputs.commit(control);
    });
}

}

Files protect(const Engines& engines, const Path& source, const Path& output, std::string_view userPassword,
    std::string_view ownerPassword, const Control& control) noexcept {
    return rewrite(engines, source, output, control, [&](Arguments& args) {
        require(!userPassword.empty() && !ownerPassword.empty() && userPassword != ownerPassword &&
            userPassword.size() <= 127 && ownerPassword.size() <= 127, "error.pdf.password_format");
        args.line("--password-mode=unicode");
        args.line("--encrypt");
        args.password("--user-password=", userPassword);
        args.password("--owner-password=", ownerPassword);
        args.line("--bits=256");
        args.line("--");
    });
}

Files unprotect(const Engines& engines, const Source& source, const Path& output, const Control& control) noexcept {
    return rewrite(engines, source.path, output, control, [&](Arguments& args) {
        args.password("--password=", source.password);
        args.line("--decrypt");
    });
}

Files compress(const Engines& engines, const Path& source, const Path& output, int jpegQuality,
    const Control& control) noexcept {
    return rewrite(engines, source, output, control, [&](Arguments& args) {
        require(jpegQuality >= 1 && jpegQuality <= 100, "error.pdf.quality");
        args.line("--object-streams=generate");
        args.line("--recompress-flate");
        args.line("--compression-level=9");
        args.line("--optimize-images");
        args.line(std::to_string(jpegQuality), "--jpeg-quality=");
    }, true);
}

Files linearize(const Engines& engines, const Path& source, const Path& output, const Control& control) noexcept {
    return rewrite(engines, source, output, control, [](Arguments& args) { args.line("--linearize"); });
}

Files repair(const Engines& engines, const Path& source, const Path& output, const Control& control) noexcept {
    return rewrite(engines, source, output, control, [](Arguments&) {});
}

}

