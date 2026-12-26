#pragma once

#include "json.h"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <set>
#include <string>
#include <string_view>

namespace mt::tools {

struct Request {
    std::int64_t id = 0;
    std::string method;
    Json payload;
};

inline constexpr std::size_t maxMessage = 64 * 1024 * 1024;
inline constexpr std::size_t maxState = 1024 * 1024;

std::optional<Request> decode(std::string_view message);
std::optional<std::int64_t> messageId(std::string_view message);
inline bool sharedEngineOperation(std::string_view name) {
    return name == "media.download.engine_state" || name == "media.download.engine_fetch";
}
bool allowedOperation(std::string_view tool, std::string_view operation);
bool allowedSave(std::string_view operation, const Json& input, const std::set<std::string>& chosen);
bool usablePath(const Json& value);

Json success(std::int64_t id, Json data = {});
Json failure(std::int64_t id, std::string_view key, std::string_view detail = {});

std::filesystem::path stateFile(std::string_view tool);
Json readState(std::string_view tool);
bool writeState(std::string_view tool, const Json& state, std::string* error = nullptr);

}
