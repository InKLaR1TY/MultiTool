#pragma once

#include "shared/settings.h"

#include <windows.h>

namespace mt::palette {

bool extensionsAllowed(const Settings& settings, bool screenReader);
bool screenReaderRunning();
bool blockExtensions();
HANDLE coreProcess();

}
