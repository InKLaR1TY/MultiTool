#pragma once

#include "json.h"

#include <filesystem>

namespace mt {

std::optional<Json> loadCatalog(const std::filesystem::path& directory, std::string_view language,
    std::string* error = nullptr);
std::string systemLanguage();
std::string uiLanguage(std::string_view setting);
bool setLanguage(std::string_view language, std::string* error = nullptr);
void setTitle(std::string_view key, std::string_view title);
std::string tr(std::string_view key);
std::string tr(std::string_view key, std::string_view language);

}
