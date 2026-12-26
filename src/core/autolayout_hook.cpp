#include "autolayout_hook.h"

#include <bcrypt.h>

#include <algorithm>
#include <future>
#include <utility>

namespace mt::core {
namespace {

constexpr WPARAM focusNotice = 1ULL << 31;
constexpr WPARAM mouseNotice = 1ULL << 30;
constexpr WPARAM upFlag = 1ULL << 29;
constexpr unsigned scanShift = 8;
constexpr unsigned timeShift = 32;
constexpr ULONG_PTR typingTag = 0x4D54414C;
constexpr DWORD inputDeadline = 120;

struct Layouts {
    HKL english = nullptr, russian = nullptr;

    HKL get(TypingLayout layout) const { return layout == TypingLayout::English ? english : russian; }
    TypingLayout current(DWORD thread) const {
        if (!thread || !english || !russian) return TypingLayout::Unknown;
        const auto actual = GetKeyboardLayout(thread);
        if (actual == english) return TypingLayout::English;
        if (actual == russian) return TypingLayout::Russian;
        return TypingLayout::Unknown;
    }
};

Layouts installedLayouts() {
    Layouts result;
    HKL layouts[64]{};
    const int count = GetKeyboardLayoutList(static_cast<int>(std::size(layouts)), layouts);
    for (int i = 0; i < count; ++i) {
        const auto id = static_cast<DWORD>(reinterpret_cast<UINT_PTR>(layouts[i]));
        if (id == 0x04090409) result.english = layouts[i];
        if (id == 0x04190419) result.russian = layouts[i];
    }
    return result;
}

bool tracksRelease(unsigned key) {
    return key == VK_CAPITAL || key == VK_LWIN || key == VK_RWIN || (key >= VK_LSHIFT && key <= VK_RMENU);
}

bool shortcutDown() {
    return GetAsyncKeyState(VK_CONTROL) < 0 || GetAsyncKeyState(VK_MENU) < 0 ||
        GetAsyncKeyState(VK_LWIN) < 0 || GetAsyncKeyState(VK_RWIN) < 0;
}

bool capsOn() {
    bool on = false;
    std::thread([&on] {
        MSG message{};
        PeekMessageW(&message, nullptr, 0, 0, PM_NOREMOVE);
        on = (GetKeyState(VK_CAPITAL) & 1) != 0;
    }).join();
    return on;
}

bool delivered(unsigned vk) {
    for (int i = 0; i < 20; ++i, Sleep(1)) if (GetAsyncKeyState(static_cast<int>(vk)) < 0) return true;
    return false;
}

constexpr int modifierKeys[] = {VK_LSHIFT, VK_RSHIFT, VK_LCONTROL, VK_RCONTROL, VK_LMENU, VK_RMENU, VK_LWIN, VK_RWIN};

struct TypingBatch {
    std::array<INPUT, 256> events{};
    UINT count = 0;

    ~TypingBatch() { SecureZeroMemory(events.data(), sizeof(events)); }

    void add(WORD vk, WORD scan, DWORD flags) {
        for (const DWORD edge : {0UL, static_cast<DWORD>(KEYEVENTF_KEYUP)}) {
            auto& input = events[count++];
            input.type = INPUT_KEYBOARD;
            input.ki = {vk, scan, flags | edge, 0, typingTag};
        }
    }
};

}

thread_local AutoLayoutHook* AutoLayoutHook::active_ = nullptr;

AutoLayoutHook::~AutoLayoutHook() {
    stop();
}

bool AutoLayoutHook::configure(HWND window, bool enabled, std::vector<std::wstring> excluded, std::optional<Hotkey> hotkey) {
    if (!enabled) {
        stop();
        return true;
    }
    receiver_ = window;
    excluded_ = std::move(excluded);
    hotkey_ = hotkey;
    if (!hook_.joinable() && !start()) return false;
    refresh(true);
    return true;
}

bool AutoLayoutHook::start() {
    static_assert(std::atomic<std::uint64_t>::is_always_lock_free);
    std::uint64_t salt = 0;
    if (!salted_) {
        if (BCryptGenRandom(nullptr, reinterpret_cast<PUCHAR>(&salt), sizeof(salt), BCRYPT_USE_SYSTEM_PREFERRED_RNG) < 0)
            return false;
        state_.setSalt(salt);
        salted_ = true;
    }
    keys_.fill(false);
    for (const auto vk : modifierKeys)
        keys_[vk] = GetAsyncKeyState(vk) < 0;
    caps_ = capsOn();
    std::promise<DWORD> ready;
    auto result = ready.get_future();
    hook_ = std::thread([this, signal = std::move(ready)]() mutable {
        MSG msg{};
        PeekMessageW(&msg, nullptr, 0, 0, PM_NOREMOVE);
        active_ = this;
        const auto module = GetModuleHandleW(nullptr);
        const auto keyHook = SetWindowsHookExW(WH_KEYBOARD_LL, keyboard, module, 0);
        const auto mouseHook = SetWindowsHookExW(WH_MOUSE_LL, mouseClick, module, 0);
        const auto frontHook = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr,
            focusChanged, 0, 0, WINEVENT_OUTOFCONTEXT);
        const auto fieldHook = SetWinEventHook(EVENT_OBJECT_FOCUS, EVENT_OBJECT_FOCUS, nullptr,
            focusChanged, 0, 0, WINEVENT_OUTOFCONTEXT);
        const auto desktopHook = SetWinEventHook(EVENT_SYSTEM_DESKTOPSWITCH, EVENT_SYSTEM_DESKTOPSWITCH, nullptr,
            focusChanged, 0, 0, WINEVENT_OUTOFCONTEXT);
        const bool installed = keyHook && mouseHook && frontHook && fieldHook && desktopHook;
        signal.set_value(installed ? GetCurrentThreadId() : 0);
        if (installed) while (GetMessageW(&msg, nullptr, 0, 0) > 0) DispatchMessageW(&msg);
        for (const auto hook : {desktopHook, fieldHook, frontHook}) if (hook) UnhookWinEvent(hook);
        for (const auto hook : {mouseHook, keyHook}) if (hook) UnhookWindowsHookEx(hook);
        active_ = nullptr;
    });
    hookId_ = result.get();
    if (!hookId_) hook_.join();
    return hookId_ != 0;
}

void AutoLayoutHook::stop() {
    if (hookId_) {
        PostThreadMessageW(hookId_, WM_QUIT, 0, 0);
        hook_.join();
        hookId_ = 0;
    }
    if (probe_) {
        probe_->stop();
        probe_.reset();
    }
    if (receiver_) {
        KillTimer(receiver_, typingTimer);
        MSG msg{};
        while (PeekMessageW(&msg, receiver_, typingMessage, typingProbeMessage, PM_REMOVE)) {}
    }
    processed_ = sequence_;
    hotkeyPending_ = false;
    ++generation_;
    state_.focus();
    target_ = {};
    access_ = TypingAccess::Unknown;
}

void AutoLayoutHook::post(WPARAM key) {
    const auto sequence = ++sequence_;
    PostMessageW(receiver_, typingMessage, key, static_cast<LPARAM>(sequence));
}

LRESULT CALLBACK AutoLayoutHook::keyboard(int code, WPARAM message, LPARAM data) {
    if (code == HC_ACTION && active_) {
        const auto& key = *reinterpret_cast<const KBDLLHOOKSTRUCT*>(data);
        if (!(key.flags & LLKHF_INJECTED) && key.dwExtraInfo != typingTag &&
            (!(key.flags & LLKHF_UP) || tracksRelease(key.vkCode))) {
            const auto payload = (key.vkCode & 0xff) | ((key.scanCode & 0xffULL) << scanShift) |
                ((key.flags & LLKHF_UP) ? upFlag : 0) | (static_cast<WPARAM>(key.time) << timeShift);
            active_->post(payload);
        }
    }
    return CallNextHookEx(nullptr, code, message, data);
}

LRESULT CALLBACK AutoLayoutHook::mouseClick(int code, WPARAM message, LPARAM data) {
    if (code == HC_ACTION && active_ && (message == WM_LBUTTONDOWN || message == WM_RBUTTONDOWN ||
        message == WM_MBUTTONDOWN || message == WM_XBUTTONDOWN || message == WM_MOUSEWHEEL || message == WM_MOUSEHWHEEL)) {
        const auto& mouse = *reinterpret_cast<const MSLLHOOKSTRUCT*>(data);
        if (!(mouse.flags & LLMHF_INJECTED)) active_->post(mouseNotice);
    }
    return CallNextHookEx(nullptr, code, message, data);
}

void CALLBACK AutoLayoutHook::focusChanged(HWINEVENTHOOK, DWORD, HWND, LONG, LONG, DWORD, DWORD) {
    if (active_) {
        ++active_->focusVersion_;
        active_->post(focusNotice);
    }
}

void AutoLayoutHook::refresh(bool force) {
    const auto version = focusVersion_.load();
    const auto target = typingTarget();
    const auto probeVersion = probe_ ? probe_->version() : 0;
    if (!force && target == target_ && version == focusSeen_ && (classic_ || probeVersion == probeSeen_)) return;
    focusSeen_ = version;
    probeSeen_ = probeVersion;
    hotkeyPending_ = false;
    if (target.front != target_.front) {
        const bool caps = capsOn();
        if (sequence_ == processed_) caps_ = caps;
    }
    state_.focus(target == target_);
    target_ = target;
    access_ = TypingAccess::Unknown;
    classic_ = false;
    ++generation_;
    if (!permittedTyping(target, excluded_)) {
        state_.focus();
        return;
    }
    access_ = classicTyping(target.focus);
    classic_ = access_ != TypingAccess::Unknown;
    state_.access(access_, access_ == TypingAccess::Allowed && classicEmpty(target.focus));
    if (classic_) return;
    access_ = TypingAccess::Checking;
    state_.access(access_);
    openProbe();
    probe_->request(target, generation_);
}

void AutoLayoutHook::openProbe() {
    if (probe_) return;
    probe_ = std::make_shared<TypingProbe>(receiver_, typingProbeMessage);
    std::thread([worker = probe_] { worker->run(); }).detach();
}

void AutoLayoutHook::probe(WPARAM access, LPARAM generation) {
    if (!hookId_) return;
    if (access == typingFocusChanged) {
        refresh();
        schedule();
        return;
    }
    if (!probe_ || static_cast<std::uint64_t>(generation) != generation_ || focusVersion_ != focusSeen_ ||
        (!classic_ && probe_->version() != probeSeen_) || typingTarget() != target_) return;
    if (access == typingTextRead) {
        state_.before(probe_->takeText());
        return;
    }
    if (classic_) return;
    access_ = static_cast<TypingAccess>(access & ~typingEmptyField);
    state_.access(access_, (access & typingEmptyField) != 0);
}

void AutoLayoutHook::readModifiers() {
    std::array<bool, std::size(modifierKeys)> down{};
    for (std::size_t i = 0; i < down.size(); ++i) down[i] = GetAsyncKeyState(modifierKeys[i]) < 0;
    if (sequence_ != processed_) return;
    for (std::size_t i = 0; i < down.size(); ++i) keys_[modifierKeys[i]] = down[i];
}

unsigned AutoLayoutHook::shortcutModifiers() const {
    return (keys_[VK_LSHIFT] || keys_[VK_RSHIFT] ? MOD_SHIFT : 0u) |
        (keys_[VK_LCONTROL] || keys_[VK_RCONTROL] ? MOD_CONTROL : 0u) |
        (keys_[VK_LMENU] || keys_[VK_RMENU] ? MOD_ALT : 0u) |
        (keys_[VK_LWIN] || keys_[VK_RWIN] ? MOD_WIN : 0u);
}

unsigned AutoLayoutHook::modifiers() const {
    const auto flags = shortcutModifiers();
    return (flags & MOD_SHIFT ? TypingShift : 0u) | (flags & ~MOD_SHIFT ? TypingShortcut : 0u) | (caps_ ? TypingCaps : 0u);
}

void AutoLayoutHook::dispatch(WPARAM key, LPARAM serial) {
    const auto sequence = static_cast<std::uint64_t>(serial);
    if (!hookId_ || sequence <= processed_) return;
    if (sequence != processed_ + 1) state_.mouse();
    processed_ = sequence;
    refresh();
    if (key & mouseNotice) mouse();
    if (key & (focusNotice | mouseNotice)) {
        schedule();
        return;
    }
    const auto vk = static_cast<unsigned>(key & 0xff);
    readModifiers();
    if (key & upFlag) {
        keys_[vk] = false;
        if (hotkeyPending_ && !(modifiers() & (TypingShift | TypingShortcut))) finishHotkey();
        return;
    }
    if (hotkeyPending_ && !keys_[vk]) mouse();
    if (vk == VK_CAPITAL && !keys_[vk]) caps_ = !caps_;
    if (tracksRelease(vk)) keys_[vk] = true;
    const auto age = GetTickCount() - static_cast<DWORD>(key >> timeShift);
    if (age > inputDeadline || (classic_ && classicTyping(target_.focus) != access_)) {
        state_.mouse();
        schedule();
        return;
    }
    const auto layout = access_ == TypingAccess::Allowed || access_ == TypingAccess::Checking ? installedLayouts().current(target_.thread) : TypingLayout::Unknown;
    TypingAction action;
    const bool layoutHotkey = hotkey_ && !hotkey_->doubleTap && hotkey_->key == vk && hotkey_->modifiers == shortcutModifiers();
    state_.key({vk, static_cast<unsigned>((key >> scanShift) & 0xff), modifiers(), false,
        layoutHotkey, layout, GetTickCount64() - age, sequence}, action);
    apply(action, vk);
    if (state_.unverified()) {
        openProbe();
        probe_->request(target_, generation_, true);
    }
    schedule();
}

void AutoLayoutHook::apply(const TypingAction& action, unsigned vk) {
    if (action.change == TypingChange::None) return;
    const bool arrived = !vk || delivered(vk);
    const auto layouts = installedLayouts();
    const auto targetLayout = layouts.get(action.layout);
    const auto current = layouts.current(target_.thread);
    TypingBatch batch;
    for (std::size_t i = 0; i < action.erase; ++i) batch.add(VK_BACK, 0, 0);
    for (const auto ch : action.text.view()) batch.add(0, ch, KEYEVENTF_UNICODE);
    const bool valid = arrived && current != TypingLayout::Unknown &&
        (action.change == TypingChange::Undo || current == otherLayout(action.layout)) &&
        access_ == TypingAccess::Allowed && (!classic_ || classicTyping(target_.focus) == TypingAccess::Allowed) &&
        !shortcutDown() && (classic_ || (probe_ && probe_->version() == probeSeen_)) &&
        !coversMonitor(target_.front) && typingTarget() == target_ && focusVersion_ == focusSeen_ && sequence_ == action.sequence;
    UINT sent = 0;
    if (valid) sent = SendInput(batch.count, batch.events.data(), sizeof(INPUT));
    if ((sent & 1) != 0 && sent < batch.count) SendInput(1, &batch.events[sent], sizeof(INPUT));
    const bool complete = sent == batch.count;
    if (complete && targetLayout && typingTarget() == target_ && focusVersion_ == focusSeen_)
        PostMessageW(target_.focus, WM_INPUTLANGCHANGEREQUEST, 0, reinterpret_cast<LPARAM>(targetLayout));
    state_.complete(action, action.sequence, complete);
    if (!complete || sequence_ != action.sequence) state_.mouse();
}

void AutoLayoutHook::schedule() {
    if (state_.pending()) {
        if (!SetTimer(receiver_, typingTimer, static_cast<UINT>(typingTimeout), nullptr)) state_.mouse();
    } else KillTimer(receiver_, typingTimer);
}

void AutoLayoutHook::timer() {
    state_.idle(GetTickCount64());
    schedule();
}

void AutoLayoutHook::mouse() {
    if (!hookId_) return;
    hotkeyPending_ = false;
    state_.mouse();
    schedule();
}

bool AutoLayoutHook::undoHotkey() {
    if (!hookId_) return false;
    const auto latest = sequence_.load();
    MSG message{};
    while (processed_ < latest && PeekMessageW(&message, receiver_, typingMessage, typingMessage, PM_REMOVE))
        dispatch(message.wParam, message.lParam);
    refresh();
    state_.idle(GetTickCount64());
    if (!state_.canUndo() || sequence_ != processed_) return false;
    if ((modifiers() & (TypingShift | TypingShortcut)) || shortcutDown()) {
        hotkeyPending_ = true;
        return true;
    }
    return finishHotkey();
}

bool AutoLayoutHook::finishHotkey() {
    hotkeyPending_ = false;
    TypingAction action;
    state_.hotkey(installedLayouts().current(target_.thread), GetTickCount64(), processed_, action);
    apply(action);
    schedule();
    return action.change != TypingChange::None;
}

}
