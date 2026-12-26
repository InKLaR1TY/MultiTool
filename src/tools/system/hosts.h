#pragma once

#include "common.h"

#include <functional>
#include <optional>

namespace mt::system {

std::optional<std::size_t> wrongHostsLine(std::string_view text, std::string_view known = {});
std::string hostsText(std::string_view bytes);
std::string digestOf(std::string_view bytes);
using ReplaceStep = std::function<DWORD(const std::filesystem::path& file, const std::filesystem::path& next, const std::filesystem::path& backup)>;
void replaceHosts(const std::filesystem::path& file, std::string_view text, std::string_view digest, const ReplaceStep& replace = {});
std::vector<std::filesystem::path> hostsCopies(const std::filesystem::path& folder);
void keepHostsCopy(const std::filesystem::path& folder, std::string_view bytes, const SYSTEMTIME& time);

}
