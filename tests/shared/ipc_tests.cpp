#include "ipc.h"
#include "test.h"
#include "win_handle.h"

#include <atomic>
#include <stdexcept>
#include <thread>

using namespace mt;
using namespace std::chrono_literals;

namespace {

std::wstring testPipeName() {
    static unsigned long sequence = 0;
    return sessionPipeName() + L".test." + std::to_wstring(GetCurrentProcessId()) + L"." + std::to_wstring(++sequence);
}

}

MT_TEST(pipe_request_and_answer) {
    PipeServer server;
    const auto name = testPipeName();
    std::string error;
    MT_CHECK(server.start([](std::string_view type, const Json& payload) {
        return PipeReply{true, Json::Object{{"type", type}, {"echo", payload}}, {}};
    }, &error, name));
    const Json payload = Json::Object{{"text", "Привет"}};
    for (int repeat = 0; repeat < 8; ++repeat) {
        const auto result = pipeRequest("ping", payload, pipeTimeout, name);
        if (!result.ok) throw std::runtime_error(result.error);
        MT_EQ(result.payload["type"].asString(), "ping");
        MT_EQ(result.payload["echo"], payload);
    }
}

MT_TEST(pipe_refuses_oversized_client_and_wire_frame) {
    PipeServer server;
    const auto name = testPipeName();
    std::atomic<int> calls = 0;
    MT_CHECK(server.start([&](std::string_view, const Json&) {
        ++calls;
        return PipeReply{true, {}, {}};
    }, nullptr, name));
    const Json payload = Json::Object{{"large", std::string(pipeMaxFrame, 'x')}};
    MT_EQ(pipeRequest("ping", payload, pipeTimeout, name).error, "pipe.frame_too_large");

    const WinHandle raw(CreateFileW(name.c_str(), FILE_READ_DATA | FILE_WRITE_DATA | SYNCHRONIZE, 0, nullptr,
        OPEN_EXISTING, 0, nullptr));
    if (!raw) throw std::runtime_error("CreateFileW (" + std::to_string(GetLastError()) + ")");
    const unsigned char oversized[] = {1, 0, 16, 0};
    DWORD written = 0;
    MT_CHECK(WriteFile(raw.get(), oversized, sizeof(oversized), &written, nullptr));
    MT_EQ(written, sizeof(oversized));
    char header[4]{};
    DWORD read = 0;
    MT_CHECK(ReadFile(raw.get(), header, sizeof(header), &read, nullptr));
    MT_EQ(read, sizeof(header));
    MT_CHECK(header[0] > 0 && header[1] == 0 && header[2] == 0 && header[3] == 0);
    std::string response(static_cast<std::size_t>(header[0]), '\0');
    MT_CHECK(ReadFile(raw.get(), response.data(), static_cast<DWORD>(response.size()), &read, nullptr));
    MT_EQ(read, response.size());
    const auto parsed = parseJson(response);
    MT_CHECK(parsed);
    MT_CHECK(!(*parsed)["ok"].asBool());
    MT_EQ((*parsed)["error"].asString(), "pipe.frame_too_large");
    MT_EQ(calls.load(), 0);
}

MT_TEST(pipe_refuses_unknown_type) {
    PipeServer server;
    const auto name = testPipeName();
    std::atomic<int> calls = 0;
    MT_CHECK(server.start([&](std::string_view, const Json&) {
        ++calls;
        return PipeReply{true, {}, {}};
    }, nullptr, name));
    const auto result = pipeRequest("unexpected", Json::Object{}, pipeTimeout, name);
    MT_CHECK(!result.ok);
    MT_EQ(result.error, "pipe.unknown_type");
    MT_EQ(calls.load(), 0);
}

MT_TEST(pipe_client_times_out_waiting_for_answer) {
    PipeServer server;
    const auto name = testPipeName();
    std::atomic<bool> handled = false;
    MT_CHECK(server.start([&](std::string_view, const Json&) {
        handled = true;
        std::this_thread::sleep_for(400ms);
        return PipeReply{true, {}, {}};
    }, nullptr, name));
    const auto start = std::chrono::steady_clock::now();
    const auto result = pipeRequest("ping", Json::Object{}, 180ms, name);
    const auto elapsed = std::chrono::steady_clock::now() - start;
    if (!handled.load()) throw std::runtime_error(result.error);
    MT_CHECK(!result.ok);
    MT_EQ(result.error, "pipe.timeout");
    MT_CHECK(elapsed < 1s);
}

MT_TEST(pipe_error_carries_payload) {
    PipeServer server;
    const auto name = testPipeName();
    MT_CHECK(server.start([](std::string_view, const Json&) {
        return PipeReply{false, Json::Object{{"failedHotkeys", Json::Array{"menu"}}}, "core.hotkeys_failed"};
    }, nullptr, name));
    const auto result = pipeRequest("settings_changed", Json::Object{}, pipeTimeout, name);
    MT_CHECK(!result.ok);
    MT_EQ(result.error, "core.hotkeys_failed");
    MT_EQ(result.payload["failedHotkeys"].asArray().size(), 1U);
}

MT_TEST(pipe_server_notices_a_client_that_gave_up) {
    PipeServer server;
    const auto name = testPipeName();
    std::atomic<bool> before = false;
    std::atomic<bool> after = true;
    std::atomic<bool> finished = false;
    MT_CHECK(!server.clientConnected());
    MT_CHECK(server.start([&](std::string_view, const Json&) {
        before = server.clientConnected();
        std::this_thread::sleep_for(400ms);
        after = server.clientConnected();
        finished = true;
        return PipeReply{true, {}, {}};
    }, nullptr, name));
    MT_EQ(pipeRequest("ping", Json::Object{}, 150ms, name).error, "pipe.timeout");
    for (int i = 0; i < 100 && !finished; ++i) std::this_thread::sleep_for(15ms);
    MT_CHECK(finished && before && !after);
}
