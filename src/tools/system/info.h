#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace mt::system {

struct Adapter {
    std::string name;
    std::int64_t memory = 0;
};

std::vector<Adapter> distinct(std::vector<Adapter> adapters);
std::string deviceText(std::string_view bytes);
std::string windowsName(std::string product, std::uint32_t build);
std::optional<int> batteryHealth(std::uint32_t full, std::uint32_t designed);

}
