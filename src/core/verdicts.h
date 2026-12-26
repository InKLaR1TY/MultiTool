#pragma once

#include <windows.h>

#include <array>
#include <atomic>
#include <cstdint>

namespace mt::core {

enum class Verdict : unsigned { Unknown, Excluded, Allowed, Instant };

class VerdictTable {
public:
    static constexpr std::size_t capacity = 64;

    Verdict find(DWORD process) const noexcept {
        for (const auto& slot : slots_) {
            const auto value = slot.load(std::memory_order_relaxed);
            if (process && static_cast<DWORD>(value >> 32) == process) return static_cast<Verdict>(value & 3U);
        }
        return Verdict::Unknown;
    }

    void store(DWORD process, Verdict verdict) noexcept {
        if (!process) return;
        std::size_t target = capacity;
        for (std::size_t i = 0; i < capacity; ++i) {
            const auto owner = static_cast<DWORD>(slots_[i].load(std::memory_order_relaxed) >> 32);
            if (owner == process) {
                target = i;
                break;
            }
            if (!owner && target == capacity) target = i;
        }
        if (target == capacity) {
            target = oldest_;
            oldest_ = (oldest_ + 1) % capacity;
        }
        slots_[target].store((static_cast<std::uint64_t>(process) << 32) | static_cast<std::uint64_t>(verdict),
            std::memory_order_relaxed);
    }

    void clear() noexcept {
        for (auto& slot : slots_) slot.store(0, std::memory_order_relaxed);
        oldest_ = 0;
    }

private:
    std::array<std::atomic<std::uint64_t>, capacity> slots_{};
    std::size_t oldest_ = 0;
};

static_assert(std::atomic<std::uint64_t>::is_always_lock_free);

}
