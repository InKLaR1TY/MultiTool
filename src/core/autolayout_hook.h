#pragma once

#include "autolayout_focus.h"
#include "input.h"

#include <atomic>
#include <memory>
#include <thread>

namespace mt::core {

inline constexpr UINT typingMessage = WM_APP + 10;
inline constexpr UINT typingProbeMessage = WM_APP + 11;
inline constexpr UINT_PTR typingTimer = 8;

class AutoLayoutHook {
public:
    ~AutoLayoutHook();
    bool configure(HWND window, bool enabled, std::vector<std::wstring> excluded, std::optional<Hotkey> hotkey);
    void stop();
    void dispatch(WPARAM key, LPARAM sequence);
    void probe(WPARAM access, LPARAM generation);
    void timer();
    void mouse();
    bool undoHotkey();

private:
    bool start();
    void refresh(bool force = false);
    void openProbe();
    void post(WPARAM key);
    void apply(const TypingAction& action, unsigned vk = 0);
    void readModifiers();
    void schedule();
    bool finishHotkey();
    unsigned modifiers() const;
    unsigned shortcutModifiers() const;
    static LRESULT CALLBACK keyboard(int code, WPARAM message, LPARAM data);
    static LRESULT CALLBACK mouseClick(int code, WPARAM message, LPARAM data);
    static void CALLBACK focusChanged(HWINEVENTHOOK, DWORD, HWND, LONG, LONG, DWORD, DWORD);

    static thread_local AutoLayoutHook* active_;
    HWND receiver_ = nullptr;
    std::thread hook_;
    DWORD hookId_ = 0;
    std::atomic<std::uint64_t> sequence_{0}, focusVersion_{0};
    std::uint64_t processed_ = 0, focusSeen_ = 0, probeSeen_ = 0, generation_ = 0;
    TypingTarget target_;
    TypingAccess access_ = TypingAccess::Unknown;
    bool classic_ = false, caps_ = false, hotkeyPending_ = false, salted_ = false;
    std::array<bool, 256> keys_{};
    std::optional<Hotkey> hotkey_;
    std::vector<std::wstring> excluded_;
    std::shared_ptr<TypingProbe> probe_;
    AutoLayout state_;
};

}
