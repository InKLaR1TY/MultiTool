#pragma once

#include "json.h"

#include <filesystem>
#include <optional>
#include <string>

namespace mt {

std::filesystem::path writeJobFile(const Json& job, std::string* error = nullptr);
std::optional<Json> takeJobFile(const std::filesystem::path& path, std::string& errorKey);
bool ownJobFile(const std::filesystem::path& path);

}
