#pragma once

#include "session.h"

#include <windows.h>

namespace mt::setup {

enum class Mode { Install, Remove, Move };

int showWindow(Session session, Mode mode, const std::filesystem::path& target = {});

}
