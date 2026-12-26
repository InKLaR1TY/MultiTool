#pragma once

#include <cstdint>
#include <string>
#include <string_view>

namespace mt {

inline std::string alarmKey(std::string_view id, std::int64_t at) { return std::string(id) + "@" + std::to_string(at); }

}
