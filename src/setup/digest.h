#pragma once

#include <cstdint>
#include <filesystem>
#include <memory>
#include <span>
#include <string>

namespace mt::setup {

class Digest {
public:
    Digest();
    ~Digest();
    bool add(std::span<const std::uint8_t> bytes);
    std::string finish();

private:
    struct State;
    std::unique_ptr<State> state_;
};

std::string fileDigest(const std::filesystem::path& file);

}
