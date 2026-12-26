#include "record.h"

#include <array>

namespace mt::screen {
namespace {

constexpr std::wstring_view gifFrames = L"fps=15,scale='min(1280,iw)':-2:flags=lanczos";

std::wstring quoted(const std::wstring& value) {
    if (!value.empty() && value.find_first_of(L" \t\"") == std::wstring::npos) return value;
    std::wstring result = L"\"";
    std::size_t slashes = 0;
    for (const auto ch : value) {
        if (ch == L'\\') {
            ++slashes;
            continue;
        }
        result.append(ch == L'"' ? slashes * 2 + 1 : slashes, L'\\');
        slashes = 0;
        result += ch;
    }
    result.append(slashes * 2, L'\\');
    return result + L"\"";
}

}

RECT evenArea(RECT area) {
    area.right -= (area.right - area.left) % 2;
    area.bottom -= (area.bottom - area.top) % 2;
    return area;
}

std::vector<std::wstring> recordArguments(const RecordOptions& options, const std::filesystem::path& output) {
    const auto area = evenArea(options.area);
    return {L"-hide_banner", L"-loglevel", L"error", L"-y", L"-f", L"gdigrab", L"-framerate", std::to_wstring(options.rate),
        L"-draw_mouse", options.cursor ? L"1" : L"0", L"-offset_x", std::to_wstring(area.left), L"-offset_y", std::to_wstring(area.top),
        L"-video_size", std::to_wstring(area.right - area.left) + L"x" + std::to_wstring(area.bottom - area.top), L"-i", L"desktop",
        L"-c:v", L"libx264", L"-preset", L"veryfast", L"-crf", L"22", L"-pix_fmt", L"yuv420p", L"-f", L"matroska", output.native()};
}

std::vector<std::wstring> packArguments(const std::filesystem::path& source, const std::filesystem::path& output) {
    return {L"-hide_banner", L"-loglevel", L"error", L"-nostdin", L"-y", L"-i", source.native(), L"-c", L"copy", L"-movflags", L"+faststart",
        L"-f", L"mp4", output.native()};
}

std::vector<std::wstring> paletteArguments(const std::filesystem::path& source, const std::filesystem::path& palette) {
    return {L"-hide_banner", L"-loglevel", L"error", L"-nostdin", L"-y", L"-i", source.native(), L"-vf",
        std::wstring(gifFrames) + L",palettegen=stats_mode=diff", L"-frames:v", L"1", L"-c:v", L"png", L"-f", L"image2", L"-update", L"1", palette.native()};
}

std::vector<std::wstring> gifArguments(const std::filesystem::path& source, const std::filesystem::path& palette, const std::filesystem::path& output) {
    return {L"-hide_banner", L"-loglevel", L"error", L"-nostdin", L"-y", L"-i", source.native(), L"-f", L"png_pipe", L"-i", palette.native(), L"-filter_complex",
        L"[0:v]" + std::wstring(gifFrames) + L"[v];[v][1:v]paletteuse=dither=bayer:bayer_scale=4", L"-f", L"gif", output.native()};
}

std::wstring commandLine(const std::filesystem::path& program, const std::vector<std::wstring>& arguments) {
    auto line = quoted(program.native());
    for (const auto& argument : arguments) line += L" " + quoted(argument);
    return line;
}

bool Child::start(const std::filesystem::path& program, const std::vector<std::wstring>& arguments, std::string* error) {
    const auto refuse = [&] {
        if (error) *error = std::to_string(GetLastError());
        return false;
    };
    SECURITY_ATTRIBUTES inherit{sizeof(inherit), nullptr, TRUE};
    HANDLE read = nullptr, write = nullptr;
    if (!CreatePipe(&read, &write, &inherit, 0)) return refuse();
    WinHandle childInput(read);
    input_.reset(write);
    SetHandleInformation(write, HANDLE_FLAG_INHERIT, 0);
    WinHandle nothing(CreateFileW(L"NUL", GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &inherit, OPEN_EXISTING, 0, nullptr));
    job_.reset(CreateJobObjectW(nullptr, nullptr));
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if (!job_ || !SetInformationJobObject(job_.get(), JobObjectExtendedLimitInformation, &limits, sizeof(limits))) return refuse();
    std::array handles{childInput.get(), nothing.get()};
    SIZE_T size = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
    std::vector<std::byte> storage(size);
    const auto list = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage.data());
    if (!InitializeProcThreadAttributeList(list, 1, 0, &size)) return refuse();
    UpdateProcThreadAttribute(list, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, handles.data(), sizeof(handles), nullptr, nullptr);
    STARTUPINFOEXW startup{};
    startup.StartupInfo.cb = sizeof(startup);
    startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    startup.StartupInfo.hStdInput = childInput.get();
    startup.StartupInfo.hStdOutput = startup.StartupInfo.hStdError = nothing.get();
    startup.lpAttributeList = list;
    PROCESS_INFORMATION process{};
    auto line = commandLine(program, arguments);
    const bool started = CreateProcessW(program.c_str(), line.data(), nullptr, nullptr, TRUE,
        CREATE_NO_WINDOW | CREATE_SUSPENDED | EXTENDED_STARTUPINFO_PRESENT, nullptr, nullptr, &startup.StartupInfo, &process) != FALSE;
    const auto code = GetLastError();
    DeleteProcThreadAttributeList(list);
    if (!started) {
        SetLastError(code);
        return refuse();
    }
    process_.reset(process.hProcess);
    const WinHandle thread(process.hThread);
    if (!AssignProcessToJobObject(job_.get(), process.hProcess) || ResumeThread(process.hThread) == DWORD(-1)) {
        const bool failed = refuse();
        TerminateProcess(process.hProcess, 1);
        return failed;
    }
    return true;
}

bool Child::running() const { return process_ && WaitForSingleObject(process_.get(), 0) == WAIT_TIMEOUT; }

void Child::finish() {
    if (!input_) return;
    DWORD written = 0;
    WriteFile(input_.get(), "q", 1, &written, nullptr);
    input_.reset();
}

bool Child::wait(DWORD milliseconds) const { return !process_ || WaitForSingleObject(process_.get(), milliseconds) == WAIT_OBJECT_0; }

DWORD Child::exitCode() const {
    DWORD code = 1;
    if (process_) GetExitCodeProcess(process_.get(), &code);
    return code;
}

void Child::kill() {
    if (running()) TerminateProcess(process_.get(), 1);
    wait(3000);
}

}
