#pragma once

#include "strings.h"

#include <windows.h>

#include <string>

namespace mt {

inline std::string zoneMark(const DYNAMIC_TIME_ZONE_INFORMATION& zone) {
    return wideToUtf8(zone.TimeZoneKeyName).value_or("") + " " + std::to_string(zone.Bias) + (zone.DynamicDaylightTimeDisabled ? " fixed" : "");
}

inline std::string zoneMark() {
    DYNAMIC_TIME_ZONE_INFORMATION zone{};
    return GetDynamicTimeZoneInformation(&zone) == TIME_ZONE_ID_INVALID ? "" : zoneMark(zone);
}

}
