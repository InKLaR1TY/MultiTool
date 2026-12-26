#include "autolayout.h"

#include <windows.h>

#include <algorithm>
#include <cwctype>

namespace mt::core {
namespace {

constexpr std::wstring_view unshifted = LR"(1234567890-=qwertyuiop[]asdfghjkl;'`\zxcvbnm,./)";
constexpr std::wstring_view shifted = LR"(!@#$%^&*()_+QWERTYUIOP{}ASDFGHJKL:"~|ZXCVBNM<>?)";
static_assert(unshifted.size() == shifted.size());

wchar_t typeCharacter(TypingKey event) {
    constexpr unsigned scans[] = {
        2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13,
        16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27,
        30, 31, 32, 33, 34, 35, 36, 37, 38, 39, 40, 41, 43,
        44, 45, 46, 47, 48, 49, 50, 51, 52, 53
    };
    static_assert(std::size(scans) == unshifted.size());
    if (!((event.vk >= '0' && event.vk <= '9') || (event.vk >= 'A' && event.vk <= 'Z') ||
        (event.vk >= VK_OEM_1 && event.vk <= VK_OEM_3) || (event.vk >= VK_OEM_4 && event.vk <= VK_OEM_8))) return 0;
    for (std::size_t i = 0; i < std::size(scans); ++i) {
        if (event.scan != scans[i]) continue;
        const auto base = unshifted[i];
        const bool shift = (event.modifiers & TypingShift) != 0;
        const bool caps = (event.modifiers & TypingCaps) != 0;
        const auto upper = shifted[i];
        if (event.layout == TypingLayout::Russian) {
            if (const auto ch = layoutLetter((shift != caps) ? upper : base, TypingLayout::English)) return ch;
            if (base == L'/') return shift ? L',' : L'.';
            if (caps && !shift) return base;
            if (shift && base >= L'1' && base <= L'9')
                return std::wstring_view(L"!\"№;%:?*(")[static_cast<std::size_t>(base - L'1')];
        }
        return ((base >= L'a' && base <= L'z') ? shift != caps : shift) ? upper : base;
    }
    return 0;
}

void append(LayoutWord& word, std::wstring_view text) {
    std::ranges::copy(text, word.data.begin() + static_cast<std::ptrdiff_t>(word.size));
    word.size += text.size();
}

bool follows(std::wstring_view text, std::wstring_view ending) {
    return text.size() >= ending.size() && std::ranges::equal(text.substr(text.size() - ending.size()), ending,
        [](wchar_t seen, wchar_t typed) { return seen == typed || (typed == L' ' && iswspace(seen)); });
}

bool modifier(unsigned vk) {
    return vk == VK_SHIFT || vk == VK_CONTROL || vk == VK_MENU || vk == VK_CAPITAL ||
        vk == VK_LWIN || vk == VK_RWIN || (vk >= VK_LSHIFT && vk <= VK_RMENU);
}

}

void AutoLayout::focus(bool sameTarget) {
    if (sameTarget) boundary_ = false;
    else {
        clear(false);
        layout_ = TypingLayout::Unknown;
    }
    access_ = TypingAccess::Unknown;
    untouched_ = true;
}

void AutoLayout::mouse() { clear(false); untouched_ = false; }

void AutoLayout::access(TypingAccess access, bool empty) {
    if (access != access_) {
        const bool start = access == TypingAccess::Allowed && untouched_ && empty;
        if (access != TypingAccess::Checking && (access != TypingAccess::Allowed || access_ != TypingAccess::Checking || start)) clear(start);
    }
    access_ = access;
}

void AutoLayout::before(std::wstring_view text) {
    if (!unverified()) return;
    const auto word = word_.view();
    for (auto size = std::min(word.size(), text.size()); size >= std::min<std::size_t>(word.size(), 2); --size) {
        if (!text.ends_with(word.substr(0, size))) continue;
        if (size == text.size() || iswspace(text[text.size() - size - 1])) {
            if (!follows(text.substr(0, text.size() - size), earlier_.view())) forget();
            boundary_ = true;
            return;
        }
    }
}

void AutoLayout::forget() {
    earlier_.clear();
    earlierFixed_.clear();
    lastEarlier_ = 0;
}

void AutoLayout::clear(bool boundary) {
    forget();
    word_.clear();
    typed_.clear();
    undo_.clear();
    boundary_ = boundary;
}

void AutoLayout::idle(std::uint64_t now) {
    if (now - last_ >= typingTimeout) clear(false);
}

std::uint64_t AutoLayout::hash(std::wstring_view word, TypingLayout source) const {
    std::uint64_t value = salt_ ^ static_cast<unsigned>(source);
    for (auto ch : word) {
        if (ch >= L'A' && ch <= L'Z') ch = static_cast<wchar_t>(ch - L'A' + L'a');
        if (ch >= L'А' && ch <= L'Я') ch = static_cast<wchar_t>(ch - L'А' + L'а');
        if (ch == L'Ё') ch = L'ё';
        value = (value ^ static_cast<unsigned>(ch)) * 0x100000001b3ULL;
    }
    return value;
}

void AutoLayout::key(TypingKey event, TypingAction& action) {
    action.text.clear();
    action.change = TypingChange::None;
    if (event.injected) return;
    untouched_ = false;
    if (pending()) idle(event.time);
    last_ = event.time;
    if ((access_ != TypingAccess::Allowed && access_ != TypingAccess::Checking) || event.layout == TypingLayout::Unknown) {
        clear(false);
        return;
    }
    if (event.layoutHotkey || modifier(event.vk)) {
        if (event.layoutHotkey || (event.modifiers & TypingShortcut)) {
            word_.clear();
            forget();
            boundary_ = false;
        }
        return;
    }
    if (event.vk == VK_BACK && !(event.modifiers & (TypingShift | TypingShortcut))) {
        if (undo_.size) undo(event.layout, event.sequence, true, action);
        else if (word_.size) word_.data[--word_.size] = 0;
        else {
            forget();
            boundary_ = false;
        }
        return;
    }
    undo_.clear();
    if (layout_ != event.layout) {
        if (word_.size) boundary_ = false;
        word_.clear();
        forget();
        layout_ = event.layout;
    }
    if (event.modifiers & TypingShortcut) {
        clear(false);
        return;
    }
    if (event.vk == VK_SPACE && !(event.modifiers & TypingShift)) {
        space(event, action);
        word_.clear();
        boundary_ = true;
        return;
    }
    if (event.vk == VK_RETURN || event.vk == VK_TAB) {
        clear(true);
        return;
    }
    const auto ch = typeCharacter(event);
    if (!ch || word_.size >= word_.data.size() - 1) {
        clear(false);
        return;
    }
    word_.data[word_.size++] = ch;
}

void AutoLayout::space(TypingKey event, TypingAction& action) {
    const auto typed = word_.view();
    auto guess = LayoutGuess::No;
    if (boundary_ && !typed.empty()) guess = judgeLayout(typed, event.layout, action.text);
    if (guess != LayoutGuess::No && ignored_.contains(hash(typed.substr(0, action.text.converted), event.layout))) guess = LayoutGuess::No;
    if (guess == LayoutGuess::Maybe && action.text.converted > 1 && lastEarlier_ > 1) guess = LayoutGuess::Yes;
    if (guess == LayoutGuess::No) {
        action.text.clear();
        forget();
        return;
    }
    if (earlier_.size + typed.size() + 1 > earlier_.data.size()) forget();
    const auto start = earlier_.size;
    const auto converted = action.text.converted;
    append(earlier_, typed);
    append(earlierFixed_, action.text.view());
    append(earlier_, L" ");
    append(earlierFixed_, L" ");
    action.text.clear();
    if (guess == LayoutGuess::Maybe || access_ != TypingAccess::Allowed) {
        lastEarlier_ = converted;
        return;
    }
    action.text = earlierFixed_;
    action.start = start;
    action.converted = converted;
    action.change = TypingChange::Replace;
    action.layout = otherLayout(event.layout);
    action.erase = earlier_.size;
    action.sequence = event.sequence;
    typed_ = earlier_;
    forget();
}

void AutoLayout::hotkey(TypingLayout layout, std::uint64_t now, std::uint64_t sequence, TypingAction& action) {
    idle(now);
    undo(layout, sequence, false, action);
}

void AutoLayout::undo(TypingLayout layout, std::uint64_t sequence, bool backspace, TypingAction& action) {
    action.text.clear();
    action.change = TypingChange::None;
    if (access_ == TypingAccess::Allowed && undo_.size && (layout == undoLayout_ || layout == otherLayout(undoLayout_))) {
        action.text = undo_;
        action.start = start_;
        action.converted = converted_;
        action.erase = undo_.size - (backspace ? 1 : 0);
        action.change = TypingChange::Undo;
        action.layout = undoLayout_;
        action.sequence = sequence;
    }
    clear(false);
}

void AutoLayout::complete(const TypingAction& action, std::uint64_t latest, bool sent) {
    if (!sent || action.sequence != latest) {
        clear(false);
        return;
    }
    if (action.change == TypingChange::Replace) {
        undo_ = typed_;
        typed_.clear();
        undoLayout_ = otherLayout(action.layout);
        start_ = action.start;
        converted_ = action.converted;
        layout_ = action.layout;
    }
    if (action.change == TypingChange::Undo) {
        ignored_.insert(hash(action.text.view().substr(action.start, action.converted), action.layout));
        layout_ = action.layout;
        boundary_ = true;
    }
}

}
