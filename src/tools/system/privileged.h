#pragma once

#include "json.h"

namespace mt::system {

Json writeHosts(const Json& input);
Json writeMachineVariable(const Json& input);
Json switchMachineStartup(const Json& input);
Json readWifiKey(const Json& input);

}
