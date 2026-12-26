#pragma once

#include "json.h"

#include <windows.h>

#include <functional>
#include <map>
#include <stdexcept>
#include <stop_token>
#include <string>

namespace mt::web {

struct Call {
    std::stop_token stop;
    std::function<void(Json)> progress;
    HWND window = nullptr;
    HWND target = nullptr;
};

using Operation = std::function<Json(const Json& input, Call& call)>;

struct Module {
    std::map<std::string, Operation, std::less<>> operations;
};

struct ToolError : std::runtime_error {
    explicit ToolError(std::string errorKey, std::string errorDetail = {})
        : std::runtime_error(errorKey), key(std::move(errorKey)), detail(std::move(errorDetail)) {}

    std::string key, detail;
};

inline void stopIfAsked(const Call& call) {
    if (call.stop.stop_requested()) throw ToolError("tools.error.cancelled");
}

}
