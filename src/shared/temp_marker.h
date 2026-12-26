#pragma once

#include <filesystem>
#include <utility>

namespace mt {

class TempMarker {
public:
    TempMarker() = default;
    explicit TempMarker(const std::filesystem::path& target);
    TempMarker(TempMarker&& other) noexcept : marker_(std::exchange(other.marker_, {})) {}
    TempMarker& operator=(TempMarker&& other) noexcept {
        marker_ = std::exchange(other.marker_, {});
        return *this;
    }
    void release();

private:
    std::filesystem::path marker_;
};

void removeAbandonedTempFiles();

}
