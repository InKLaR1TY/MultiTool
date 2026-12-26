#pragma once

#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace mt::system {

struct Microphone {
    std::string id;
    bool muted = false;
    std::function<void(bool mute)> set;
    std::function<bool()> now;
};

bool switchMicrophones(const std::vector<Microphone>& devices, const std::filesystem::path& memory);

}
