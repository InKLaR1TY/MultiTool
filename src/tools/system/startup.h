#pragma once

#include "common.h"

#include <array>
#include <cstdint>
#include <functional>
#include <span>

namespace mt::system {

struct StartupSource {
    std::string_view id;
    bool machine;
    const wchar_t* run;
    REGSAM view;
    const wchar_t* approved;
};

std::span<const StartupSource> startupSources();
const StartupSource& startupSource(std::string_view id);
bool startupEnabled(std::span<const std::uint8_t> approval);
std::array<std::uint8_t, 12> startupApproval(bool enabled, FILETIME time);
std::wstring programOf(std::wstring_view command, const std::function<bool(const std::wstring&)>& exists);

}
