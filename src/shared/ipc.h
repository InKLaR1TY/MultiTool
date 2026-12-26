#pragma once

#include "json.h"

#include <chrono>
#include <functional>
#include <memory>

namespace mt {

inline constexpr std::size_t pipeMaxFrame = 1024 * 1024;
inline constexpr std::chrono::milliseconds pipeTimeout{2000};

struct PipeReply {
    bool ok = false;
    Json payload;
    std::string error;
};

using PipeHandler = std::function<PipeReply(std::string_view type, const Json& payload)>;

std::wstring sessionPipeName();
std::wstring pipeName();
std::wstring recordStopName();
PipeReply pipeRequest(std::string_view type, const Json& payload = Json::Object{},
    std::chrono::milliseconds timeout = pipeTimeout, std::wstring_view name = {});

class PipeServer {
public:
    PipeServer();
    ~PipeServer();

    PipeServer(const PipeServer&) = delete;
    PipeServer& operator=(const PipeServer&) = delete;

    bool start(PipeHandler handler, std::string* error = nullptr, std::wstring_view name = {});
    void stop();
    bool clientConnected() const;

private:
    struct State;
    std::unique_ptr<State> state_;
};

}
