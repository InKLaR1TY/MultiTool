#pragma once

#include <cstdint>

namespace mt::system {

enum class Due { Wait, Now, Missed };

Due dueState(std::int64_t deadline, std::int64_t now);

}
