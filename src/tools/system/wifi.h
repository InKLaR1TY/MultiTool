#pragma once

#include "common.h"

namespace mt::system {

struct WifiProfile {
    std::wstring ssid, authentication, key;
    bool hidden = false, sealed = false, hasKey = false;
};

WifiProfile readWifiProfile(std::wstring_view xml);

}
