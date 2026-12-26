#include "ipc.h"
#include "paths.h"
#include "win_error.h"
#include "win_handle.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <stdexcept>
#include <system_error>
#include <thread>

namespace mt {
namespace {

using Clock = std::chrono::steady_clock;

class Deadline {
public:
    explicit Deadline(std::chrono::milliseconds timeout) : end_(Clock::now() + timeout) {}

    DWORD remaining() const {
        const auto duration = std::chrono::ceil<std::chrono::milliseconds>(end_ - Clock::now()).count();
        return static_cast<DWORD>(std::max(duration, decltype(duration){0}));
    }

private:
    Clock::time_point end_;
};

class PipeIo {
public:
    explicit PipeIo(HANDLE pipe, HANDLE stop = nullptr)
        : pipe_(pipe), stop_(stop), event_(CreateEventW(nullptr, TRUE, FALSE, nullptr)) {}

    bool valid() const { return static_cast<bool>(event_); }

    DWORD connect() {
        auto request = overlapped();
        if (ConnectNamedPipe(pipe_, &request)) return ERROR_SUCCESS;
        const DWORD error = GetLastError();
        if (error == ERROR_PIPE_CONNECTED) return ERROR_SUCCESS;
        if (error != ERROR_IO_PENDING) return error;
        DWORD completed = 0;
        return wait(request, INFINITE, completed);
    }

    DWORD read(char* buffer, std::size_t size, const Deadline& deadline) {
        return transfer(buffer, size, deadline, ReadFile);
    }

    DWORD write(const char* buffer, std::size_t size, const Deadline& deadline) {
        return transfer(buffer, size, deadline, WriteFile);
    }

private:
    OVERLAPPED overlapped() const {
        ResetEvent(event_.get());
        OVERLAPPED request{};
        request.hEvent = event_.get();
        return request;
    }

    DWORD wait(OVERLAPPED& request, DWORD timeout, DWORD& completed) const {
        const HANDLE events[] = {event_.get(), stop_};
        const DWORD result = WaitForMultipleObjects(stop_ ? 2UL : 1UL, events, FALSE, timeout);
        if (result == WAIT_OBJECT_0) {
            return GetOverlappedResult(pipe_, &request, &completed, FALSE) ? ERROR_SUCCESS : GetLastError();
        }
        DWORD error = ERROR_OPERATION_ABORTED;
        if (result == WAIT_TIMEOUT) error = ERROR_TIMEOUT;
        if (result == WAIT_FAILED) error = GetLastError();
        CancelIoEx(pipe_, &request);
        GetOverlappedResult(pipe_, &request, &completed, TRUE);
        return error;
    }

    template<class Buffer, class Operation>
    DWORD transfer(Buffer buffer, std::size_t size, const Deadline& deadline, Operation operation) {
        std::size_t position = 0;
        while (position < size) {
            const DWORD timeout = deadline.remaining();
            if (timeout == 0) return ERROR_TIMEOUT;
            if (stop_ && WaitForSingleObject(stop_, 0) == WAIT_OBJECT_0) return ERROR_OPERATION_ABORTED;
            const auto length = static_cast<DWORD>(size - position);
            auto request = overlapped();
            DWORD completed = 0;
            if (!operation(pipe_, buffer + position, length, &completed, &request)) {
                const DWORD error = GetLastError();
                if (error != ERROR_IO_PENDING) return error;
                const DWORD waited = wait(request, deadline.remaining(), completed);
                if (waited != ERROR_SUCCESS) return waited;
            }
            if (!completed) return ERROR_BROKEN_PIPE;
            position += completed;
        }
        return ERROR_SUCCESS;
    }

    HANDLE pipe_;
    HANDLE stop_;
    WinHandle event_;
};

DWORD readFrame(PipeIo& pipe, std::string& payload, const Deadline& deadline) {
    std::array<unsigned char, 4> prefix{};
    const DWORD read = pipe.read(reinterpret_cast<char*>(prefix.data()), prefix.size(), deadline);
    if (read != ERROR_SUCCESS) return read;
    uint32_t length = 0;
    for (std::size_t i = 0; i < prefix.size(); ++i) {
        length |= static_cast<uint32_t>(prefix[i]) << (8 * i);
    }
    if (length > pipeMaxFrame) return ERROR_FILE_TOO_LARGE;
    payload.resize(length);
    return pipe.read(payload.data(), payload.size(), deadline);
}

DWORD writeFrame(PipeIo& pipe, std::string_view payload, const Deadline& deadline) {
    if (payload.size() > pipeMaxFrame) return ERROR_FILE_TOO_LARGE;
    std::array<unsigned char, 4> prefix{};
    for (std::size_t i = 0; i < prefix.size(); ++i) {
        prefix[i] = static_cast<unsigned char>((payload.size() >> (8 * i)) & 0xFF);
    }
    const DWORD written = pipe.write(reinterpret_cast<const char*>(prefix.data()), prefix.size(), deadline);
    return written == ERROR_SUCCESS ? pipe.write(payload.data(), payload.size(), deadline) : written;
}

std::string ioError(DWORD code) {
    switch (code) {
    case ERROR_TIMEOUT:
    case ERROR_SEM_TIMEOUT: return "pipe.timeout";
    case ERROR_FILE_TOO_LARGE: return "pipe.frame_too_large";
    default: return "pipe.transport (" + std::to_string(code) + ")";
    }
}

bool knownType(std::string_view type) {
    constexpr std::string_view commands[] = {
        "ping", "status", "show_menu", "open_settings", "settings_changed", "alarms_changed", "alarm_state", "automations_changed", "trigger_state", "trigger_preview", "trigger_run", "trigger_result",
        "pause", "resume", "notify", "quit", "run_action"
    };
    return std::ranges::find(commands, type) != std::end(commands);
}

bool hasVersion(const Json& message) {
    return message["v"].isInt() && message["v"].asInt() == 1;
}

PipeReply handle(PipeIo& pipe, const PipeHandler& handler, const Deadline& deadline) {
    std::string bytes;
    const DWORD read = readFrame(pipe, bytes, deadline);
    if (read != ERROR_SUCCESS) return {false, {}, ioError(read)};

    const auto request = parseJson(bytes);
    if (!request || !request->isObject() || !hasVersion(*request) ||
        !(*request)["type"].isString() || !(*request)["payload"].isObject()) {
        return {false, {}, "pipe.invalid_request"};
    }
    const auto& type = (*request)["type"].asString();
    if (!knownType(type)) return {false, {}, "pipe.unknown_type"};
    if (deadline.remaining() == 0) return {false, {}, "pipe.timeout"};
    try {
        return handler(type, (*request)["payload"]);
    } catch (...) {
        return {false, {}, "pipe.handler_failed"};
    }
}

std::string replyJson(const PipeReply& reply) {
    if (!reply.ok) {
        Json answer = Json::Object{{"ok", false}, {"error", reply.error.empty() ? "pipe.handler_failed" : reply.error}};
        if (reply.payload.isObject()) answer["payload"] = reply.payload;
        return dumpJson(answer);
    }
    if (!reply.payload.isObject() && !reply.payload.isNull()) throw std::invalid_argument("Invalid response payload");
    return dumpJson(Json::Object{{"v", 1}, {"ok", true}, {"payload", reply.payload.isNull() ? Json::Object{} : reply.payload}});
}

WinHandle createListener(const std::wstring& name, std::string* error) {
    HANDLE tokenHandle = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &tokenHandle)) {
        reportWinError(error, "pipe.open_token");
        return {};
    }
    const WinHandle token(tokenHandle);
    DWORD tokenSize = 0;
    GetTokenInformation(token.get(), TokenLogonSid, nullptr, 0, &tokenSize);
    if (GetLastError() != ERROR_INSUFFICIENT_BUFFER || tokenSize < sizeof(TOKEN_GROUPS)) {
        reportWinError(error, "pipe.logon_sid");
        return {};
    }
    std::vector<unsigned char> tokenData(tokenSize);
    if (!GetTokenInformation(token.get(), TokenLogonSid, tokenData.data(), tokenSize, &tokenSize)) {
        reportWinError(error, "pipe.logon_sid");
        return {};
    }
    const auto groups = reinterpret_cast<const TOKEN_GROUPS*>(tokenData.data());
    if (groups->GroupCount != 1 || !IsValidSid(groups->Groups[0].Sid)) {
        reportWinError(error, "pipe.logon_sid", ERROR_NO_SUCH_LOGON_SESSION);
        return {};
    }
    const PSID sid = groups->Groups[0].Sid;
    const DWORD aclSize = sizeof(ACL) + sizeof(ACCESS_ALLOWED_ACE) - sizeof(DWORD) + GetLengthSid(sid);
    std::vector<unsigned char> buffer(aclSize);
    const auto acl = reinterpret_cast<ACL*>(buffer.data());
    SECURITY_DESCRIPTOR descriptor{};
    if (!InitializeAcl(acl, aclSize, ACL_REVISION) ||
        !AddAccessAllowedAce(acl, ACL_REVISION, (FILE_GENERIC_READ | FILE_GENERIC_WRITE) & ~FILE_CREATE_PIPE_INSTANCE, sid) ||
        !InitializeSecurityDescriptor(&descriptor, SECURITY_DESCRIPTOR_REVISION) ||
        !SetSecurityDescriptorDacl(&descriptor, TRUE, acl, FALSE)) {
        reportWinError(error, "pipe.security");
        return {};
    }
    SECURITY_ATTRIBUTES security{sizeof(security), &descriptor, FALSE};
    WinHandle pipe(CreateNamedPipeW(name.c_str(), PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED | FILE_FLAG_FIRST_PIPE_INSTANCE,
        PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS, 1, 65536, 65536,
        static_cast<DWORD>(pipeTimeout.count()), &security));
    if (!pipe) reportWinError(error, "pipe.create");
    return pipe;
}

bool validName(std::wstring_view name) {
    constexpr std::wstring_view prefix = L"\\\\.\\pipe\\";
    return name.starts_with(prefix) && name.size() > prefix.size() &&
        name.substr(prefix.size()).find_first_of(L"\\/") == std::wstring_view::npos &&
        name.find(L'\0') == std::wstring_view::npos;
}

}

struct PipeServer::State {
    WinHandle pipe;
    WinHandle stopEvent;
    PipeHandler handler;
    std::thread thread;

    void serve(PipeIo& io) const {
        while (WaitForSingleObject(stopEvent.get(), 0) == WAIT_TIMEOUT) {
            const DWORD connected = io.connect();
            if (connected == ERROR_NO_DATA) {
                DisconnectNamedPipe(pipe.get());
                continue;
            }
            if (connected != ERROR_SUCCESS) break;
            const Deadline deadline(pipeTimeout);
            const auto reply = handle(io, handler, deadline);
            std::string bytes;
            try {
                bytes = replyJson(reply);
                if (bytes.size() > pipeMaxFrame) bytes = replyJson({false, {}, "pipe.frame_too_large"});
            } catch (const std::invalid_argument&) {
                bytes = replyJson({false, {}, "pipe.invalid_response"});
            }
            if (writeFrame(io, bytes, deadline) == ERROR_SUCCESS) {
                char extra = 0;
                io.read(&extra, 1, deadline);
            }
            DisconnectNamedPipe(pipe.get());
        }
    }
};

std::wstring sessionPipeName() {
    DWORD session = 0;
    if (!ProcessIdToSessionId(GetCurrentProcessId(), &session)) {
        throw std::system_error(static_cast<int>(GetLastError()), std::system_category(), "ProcessIdToSessionId");
    }
    return L"\\\\.\\pipe\\MultiTool." + std::to_wstring(session);
}

std::wstring pipeName() { return sessionPipeName() + (ownDataPlace() ? L"." + dataMark() : L""); }

std::wstring recordStopName() {
    auto name = pipeName();
    std::ranges::replace(name, L'\\', L'.');
    return L"Local\\MultiTool.Record" + name;
}

PipeServer::PipeServer() = default;

PipeServer::~PipeServer() {
    stop();
}

bool PipeServer::start(PipeHandler handler, std::string* error, std::wstring_view name) {
    if (error) error->clear();
    if (state_ || !handler) {
        reportWinError(error, "pipe.start", ERROR_INVALID_PARAMETER);
        return false;
    }
    try {
        const std::wstring fullName = name.empty() ? pipeName() : std::wstring(name);
        if (!validName(fullName)) {
            reportWinError(error, "pipe.name", ERROR_INVALID_NAME);
            return false;
        }
        auto state = std::make_unique<State>();
        state->pipe = createListener(fullName, error);
        if (!state->pipe) return false;
        state->stopEvent.reset(CreateEventW(nullptr, TRUE, FALSE, nullptr));
        if (!state->stopEvent) {
            reportWinError(error, "pipe.stop_event");
            return false;
        }
        auto io = std::make_unique<PipeIo>(state->pipe.get(), state->stopEvent.get());
        if (!io->valid()) {
            reportWinError(error, "pipe.io_event");
            return false;
        }
        state->handler = std::move(handler);
        state->thread = std::thread([owner = state.get(), io = std::move(io)] {
            owner->serve(*io);
        });
        state_ = std::move(state);
        return true;
    } catch (const std::system_error& failure) {
        if (error) *error = failure.what();
        return false;
    }
}

bool PipeServer::clientConnected() const {
    return state_ && PeekNamedPipe(state_->pipe.get(), nullptr, 0, nullptr, nullptr, nullptr);
}

void PipeServer::stop() {
    if (!state_) return;
    SetEvent(state_->stopEvent.get());
    state_->thread.join();
    state_.reset();
}

PipeReply pipeRequest(std::string_view type, const Json& payload, std::chrono::milliseconds timeout, std::wstring_view name) {
    if (!payload.isObject()) return {false, {}, "pipe.invalid_request"};
    try {
        const std::wstring fullName = name.empty() ? pipeName() : std::wstring(name);
        if (!validName(fullName)) return {false, {}, "pipe.invalid_name"};
        const std::string outgoing = dumpJson(Json::Object{{"v", 1}, {"type", type}, {"payload", payload}});
        if (outgoing.size() > pipeMaxFrame) return {false, {}, "pipe.frame_too_large"};

        const Deadline deadline(std::min(timeout, pipeTimeout));
        WinHandle pipe;
        for (;;) {
            if (deadline.remaining() == 0) return {false, {}, "pipe.timeout"};
            pipe.reset(CreateFileW(fullName.c_str(), FILE_READ_DATA | FILE_WRITE_DATA | SYNCHRONIZE, 0, nullptr,
                OPEN_EXISTING, FILE_FLAG_OVERLAPPED | SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION, nullptr));
            if (pipe) break;
            const DWORD code = GetLastError();
            if (code != ERROR_PIPE_BUSY) return {false, {}, ioError(code)};
            const DWORD remaining = deadline.remaining();
            if (!remaining) return {false, {}, "pipe.timeout"};
            if (!WaitNamedPipeW(fullName.c_str(), remaining)) return {false, {}, ioError(GetLastError())};
        }

        PipeIo io(pipe.get());
        if (!io.valid()) return {false, {}, ioError(GetLastError())};
        const DWORD sent = writeFrame(io, outgoing, deadline);
        if (sent != ERROR_SUCCESS) return {false, {}, ioError(sent)};
        std::string incoming;
        const DWORD received = readFrame(io, incoming, deadline);
        if (received != ERROR_SUCCESS) return {false, {}, ioError(received)};
        const auto reply = parseJson(incoming);
        if (!reply || !reply->isObject() || !(*reply)["ok"].isBool()) return {false, {}, "pipe.invalid_response"};
        if ((*reply)["ok"].asBool()) {
            if (!hasVersion(*reply) || !(*reply)["payload"].isObject()) return {false, {}, "pipe.invalid_response"};
            return {true, (*reply)["payload"], {}};
        }
        if ((*reply)["error"].asString().empty()) return {false, {}, "pipe.invalid_response"};
        return {false, (*reply)["payload"], (*reply)["error"].asString()};
    } catch (const std::invalid_argument&) {
        return {false, {}, "pipe.invalid_request"};
    } catch (const std::system_error& failure) {
        return {false, {}, "pipe.transport (" + std::to_string(failure.code().value()) + ")"};
    }
}

}
