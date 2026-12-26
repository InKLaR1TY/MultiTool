#pragma once

#include "autolayout.h"

#include <windows.h>

#include <atomic>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace mt::core {

struct TypingTarget {
    HWND front = nullptr, focus = nullptr;
    DWORD thread = 0, process = 0;
    bool operator==(const TypingTarget&) const = default;
};

TypingTarget typingTarget();
bool permittedTyping(TypingTarget target, const std::vector<std::wstring>& excluded);
TypingAccess classicTyping(HWND focus);
bool classicEmpty(HWND focus);
bool coversMonitor(HWND window);

inline constexpr WPARAM typingFocusChanged = 4;
inline constexpr WPARAM typingEmptyField = 8;
inline constexpr WPARAM typingTextRead = 16;
inline constexpr int typingContext = 72;

class TypingProbe : public std::enable_shared_from_this<TypingProbe> {
public:
    explicit TypingProbe(HWND receiver, UINT message) : receiver_(receiver), message_(message) {}
    void request(TypingTarget target, std::uint64_t generation, bool read = false);
    std::wstring takeText();
    void run();
    void focusChanged();
    std::uint64_t version() const { return focusVersion_; }
    void stop();

private:
    const HWND receiver_;
    const UINT message_;
    std::atomic<std::uint64_t> focusVersion_{0};
    std::mutex mutex_;
    std::condition_variable changed_;
    TypingTarget target_;
    std::uint64_t generation_ = 0;
    std::wstring text_;
    bool waiting_ = false, reading_ = false, stopped_ = false;
};

}
