#pragma once

#include <string>
#include <vector>

namespace mt::system {

struct SoundSession {
    std::string key, name;
    float volume = 1;
    bool muted = false, active = false, system = false;
};

std::vector<SoundSession> groupedSessions(const std::vector<SoundSession>& sessions);

}
