#pragma once

#include "text/guess.h"

#include <cstdint>
#include <unordered_set>

namespace mt::core {

enum class TypingAccess { Unknown, Blocked, Allowed, Checking };

enum TypingModifier : unsigned { TypingShift = 1, TypingCaps = 2, TypingShortcut = 4 };

struct TypingKey {
    unsigned vk = 0;
    unsigned scan = 0;
    unsigned modifiers = 0;
    bool injected = false;
    bool layoutHotkey = false;
    TypingLayout layout = TypingLayout::Unknown;
    std::uint64_t time = 0;
    std::uint64_t sequence = 0;
};

enum class TypingChange { None, Replace, Undo };

struct TypingAction {
    LayoutWord text;
    TypingChange change = TypingChange::None;
    std::size_t erase = 0;
    TypingLayout layout = TypingLayout::Unknown;
    std::uint64_t sequence = 0;
    std::size_t start = 0;
    std::size_t converted = 0;
};

inline constexpr std::uint64_t typingTimeout = 15000;

class AutoLayout {
public:
    explicit AutoLayout(std::uint64_t salt = 0) : salt_(salt) {}
    void setSalt(std::uint64_t salt) { salt_ = salt; }
    void focus(bool sameTarget = false);
    void before(std::wstring_view text);
    void mouse();
    void access(TypingAccess access, bool empty = true);
    void idle(std::uint64_t now);
    void key(TypingKey event, TypingAction& action);
    void hotkey(TypingLayout layout, std::uint64_t now, std::uint64_t sequence, TypingAction& action);
    void complete(const TypingAction& action, std::uint64_t latest, bool sent);
    bool canUndo() const { return undo_.size != 0; }
    bool unverified() const { return !boundary_ && word_.size && access_ == TypingAccess::Allowed; }
    bool pending() const { return word_.size || undo_.size || earlier_.size; }

private:
    void clear(bool boundary);
    void forget();
    void space(TypingKey event, TypingAction& action);
    void undo(TypingLayout layout, std::uint64_t sequence, bool backspace, TypingAction& action);
    std::uint64_t hash(std::wstring_view word, TypingLayout source) const;

    LayoutWord word_, typed_, undo_, earlier_, earlierFixed_;
    std::size_t start_ = 0, converted_ = 0, lastEarlier_ = 0;
    TypingLayout layout_ = TypingLayout::Unknown, undoLayout_ = TypingLayout::Unknown;
    TypingAccess access_ = TypingAccess::Unknown;
    bool boundary_ = false, untouched_ = true;
    std::uint64_t last_ = 0;
    std::uint64_t salt_;
    std::unordered_set<std::uint64_t> ignored_;
};

}
