#include "elevated.h"

#include "job_file.h"
#include "paths.h"
#include "strings.h"

#include <aclapi.h>
#include <objbase.h>
#include <sddl.h>
#include <shellapi.h>

#include <cstring>
#include <memory>
#include <optional>
#include <vector>

namespace mt {
namespace {

constexpr std::wstring_view pipePrefix = L"\\\\.\\pipe\\MultiTool.Elevated.";
constexpr std::uint32_t replyLimit = 64 * 1024, requestLimit = 16 * 1024 * 1024;
constexpr DWORD startWait = 60000, answerWait = 60000, requestWait = 15000, endWait = 5000;

struct LocalDeleter { void operator()(void* memory) const { LocalFree(memory); } };
using Sid = std::vector<std::uint8_t>;

Sid copySid(PSID sid) {
    if (!sid || !IsValidSid(sid)) return {};
    Sid bytes(GetLengthSid(sid));
    CopySid(static_cast<DWORD>(bytes.size()), bytes.data(), sid);
    return bytes;
}

Sid tokenUser() {
    HANDLE raw = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &raw)) return {};
    const WinHandle token(raw);
    DWORD size = 0;
    GetTokenInformation(raw, TokenUser, nullptr, 0, &size);
    std::vector<std::uint8_t> data(size);
    if (!size || !GetTokenInformation(raw, TokenUser, data.data(), size, &size)) return {};
    return copySid(reinterpret_cast<TOKEN_USER*>(data.data())->User.Sid);
}

std::wstring processProgram(HANDLE process) {
    std::wstring path(32768, L'\0');
    auto size = static_cast<DWORD>(path.size());
    if (!process || !QueryFullProcessImageNameW(process, 0, path.data(), &size)) return {};
    path.resize(size);
    return path;
}

WinHandle createPipe(std::wstring& channel) {
    GUID guid{};
    wchar_t text[39]{};
    if (FAILED(CoCreateGuid(&guid)) || !StringFromGUID2(guid, text, static_cast<int>(std::size(text)))) return {};
    channel = text;
    LPWSTR user = nullptr;
    auto sid = tokenUser();
    if (sid.empty() || !ConvertSidToStringSidW(sid.data(), &user)) return {};
    const std::unique_ptr<void, LocalDeleter> ownedUser(user);
    PSECURITY_DESCRIPTOR raw = nullptr;
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW((L"D:P(A;;GA;;;SY)(A;;GA;;;BA)(A;;GA;;;" + std::wstring(user) + L")").c_str(), SDDL_REVISION_1, &raw, nullptr)) return {};
    const std::unique_ptr<void, LocalDeleter> descriptor(raw);
    SECURITY_ATTRIBUTES attributes{sizeof(attributes), raw, FALSE};
    return WinHandle(CreateNamedPipeW((std::wstring(pipePrefix) + channel).c_str(), PIPE_ACCESS_DUPLEX | FILE_FLAG_FIRST_PIPE_INSTANCE | FILE_FLAG_OVERLAPPED,
        PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS, 1, replyLimit, replyLimit, 0, &attributes));
}

class Channel {
public:
    Channel(HANDLE pipe, HANDLE other) : pipe_(pipe), other_(other), event_(CreateEventW(nullptr, TRUE, FALSE, nullptr)) {}

    bool connect() {
        OVERLAPPED state = fresh();
        if (ConnectNamedPipe(pipe_, &state)) return true;
        const auto code = GetLastError();
        DWORD count = 0;
        return code == ERROR_PIPE_CONNECTED || (code == ERROR_IO_PENDING && finish(state, startWait, count));
    }

    bool send(const Json& message) {
        auto text = dumpJson(message);
        auto size = static_cast<std::uint32_t>(text.size());
        const bool sent = move<false>(reinterpret_cast<char*>(&size), sizeof(size), answerWait) && move<false>(text.data(), size, answerWait);
        SecureZeroMemory(text.data(), text.size());
        return sent;
    }

    std::optional<Json> receive(std::uint32_t limit, DWORD wait) {
        std::uint32_t size = 0;
        if (!move<true>(reinterpret_cast<char*>(&size), sizeof(size), wait) || !size || size > limit) return std::nullopt;
        std::string text(size, '\0');
        const bool complete = move<true>(text.data(), size, wait);
        auto message = complete ? parseJson(text) : std::nullopt;
        SecureZeroMemory(text.data(), text.size());
        return message;
    }

    void waitForClose() {
        char rest = 0;
        move<true>(&rest, 1, endWait);
    }

private:
    OVERLAPPED fresh() const {
        OVERLAPPED state{};
        state.hEvent = event_.get();
        ResetEvent(event_.get());
        return state;
    }

    bool finish(OVERLAPPED& state, DWORD wait, DWORD& count) const {
        const HANDLE both[]{event_.get(), other_};
        auto result = WaitForMultipleObjects(2, both, FALSE, wait);
        if (result == WAIT_OBJECT_0 + 1) result = WaitForSingleObject(event_.get(), 500);
        if (result != WAIT_OBJECT_0) CancelIoEx(pipe_, &state);
        return GetOverlappedResult(pipe_, &state, &count, TRUE) != 0 && result == WAIT_OBJECT_0;
    }

    template<bool Reading>
    bool move(char* data, std::uint32_t size, DWORD wait) const {
        while (size) {
            OVERLAPPED state = fresh();
            DWORD count = 0;
            const BOOL started = Reading ? ReadFile(pipe_, data, size, nullptr, &state) : WriteFile(pipe_, data, size, nullptr, &state);
            if ((!started && GetLastError() != ERROR_IO_PENDING) || !finish(state, wait, count) || !count) return false;
            data += count;
            size -= count;
        }
        return true;
    }

    HANDLE pipe_, other_;
    WinHandle event_;
};

}

Json elevatedExchange(const Json& request, const ElevatedLaunch& launch, std::string& errorKey) {
    errorKey = "tools.elevated.failed";
    std::wstring name;
    const auto pipe = createPipe(name);
    if (!pipe) return {};
    const auto process = launch(name, errorKey);
    if (!process) return {};
    Channel channel(pipe.get(), process.get());
    ULONG client = 0;
    std::optional<Json> reply;
    if (channel.connect() && GetNamedPipeClientProcessId(pipe.get(), &client) && client == GetProcessId(process.get()) && channel.send(request))
        reply = channel.receive(replyLimit, answerWait);
    if (!reply || !(*reply)["ok"].isBool()) {
        DisconnectNamedPipe(pipe.get());
        WaitForSingleObject(process.get(), endWait);
        return {};
    }
    errorKey.clear();
    return std::move(*reply);
}

ElevatedLaunch elevatedTools(HWND owner) {
    return [owner](const std::wstring& channel, std::string& errorKey) {
        const auto program = (executableDir() / L"mt-tools.exe").native();
        const auto arguments = L"--elevated " + channel;
        SHELLEXECUTEINFOW info{sizeof(info)};
        info.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC | SEE_MASK_FLAG_NO_UI;
        info.hwnd = owner;
        info.lpVerb = L"runas";
        info.lpFile = program.c_str();
        info.lpParameters = arguments.c_str();
        info.nShow = SW_HIDE;
        if (ShellExecuteExW(&info)) return WinHandle(info.hProcess);
        if (GetLastError() == ERROR_CANCELLED) errorKey = "tools.elevated.declined";
        return WinHandle();
    };
}

bool processElevated() {
    HANDLE raw = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &raw)) return false;
    const WinHandle token(raw);
    TOKEN_ELEVATION elevation{};
    DWORD size = 0;
    return GetTokenInformation(raw, TokenElevation, &elevation, sizeof(elevation), &size) && elevation.TokenIsElevated;
}

bool elevatedChannel(std::wstring_view text) {
    GUID guid{};
    return text.size() == 38 && SUCCEEDED(IIDFromString(std::wstring(text).c_str(), &guid));
}

bool serveElevated(std::wstring_view channel, const std::function<Json(const Json& request)>& work) {
    if (!elevatedChannel(channel)) return false;
    const WinHandle pipe(CreateFileW((std::wstring(pipePrefix) + std::wstring(channel)).c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
        FILE_FLAG_OVERLAPPED | SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION, nullptr));
    ULONG server = 0;
    if (!pipe || !GetNamedPipeServerProcessId(pipe.get(), &server)) return false;
    const WinHandle caller(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE, server));
    const auto program = processProgram(caller.get());
    if (program.empty() || !equalsIgnoreCase(program, processProgram(GetCurrentProcess()))) return false;
    Channel exchange(pipe.get(), caller.get());
    const auto request = exchange.receive(requestLimit, requestWait);
    if (!request || !request->isObject() || !exchange.send(work(*request))) return false;
    exchange.waitForClose();
    return true;
}

}
