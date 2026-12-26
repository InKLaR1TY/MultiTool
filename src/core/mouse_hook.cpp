#include "mouse_hook.h"

#include <algorithm>
#include <array>
#include <utility>

namespace mt::core {
namespace {

constexpr ULONG_PTR replayTag = 0x4d544d4f555345ULL;
constexpr UINT answerMessage = WM_APP + 1;
constexpr LPARAM menuFailed = 0;
constexpr LPARAM menuVisible = 1;
constexpr LPARAM targetInstant = 2;
constexpr unsigned holdMask = 1023;
constexpr ULONGLONG menuGrace = 800;
constexpr ULONGLONG releaseGrace = 150;
constexpr ULONGLONG stallTime = 350;
constexpr unsigned maxStallShift = 5;
constexpr unsigned replayLimit = 3;
constexpr ULONGLONG replayRetry = 10;
constexpr ULONGLONG stuckButtonRetry = 100;

DWORD processAt(POINT point) noexcept {
    DWORD process = 0;
    if (const HWND window = WindowFromPoint(point)) GetWindowThreadProcessId(window, &process);
    return process;
}

MouseEvent mouseEvent(WPARAM message, const MSLLHOOKSTRUCT& input) noexcept {
    MouseEvent event{MouseKind::Move};
    event.x = input.pt.x;
    event.y = input.pt.y;
    switch (message) {
    case WM_LBUTTONDOWN: case WM_LBUTTONUP: event.button = MouseButton::Left; break;
    case WM_RBUTTONDOWN: case WM_RBUTTONUP: event.button = MouseButton::Right; break;
    case WM_MBUTTONDOWN: case WM_MBUTTONUP: event.button = MouseButton::Middle; break;
    case WM_XBUTTONDOWN: case WM_XBUTTONUP:
        event.button = HIWORD(input.mouseData) == XBUTTON1 ? MouseButton::X1 : MouseButton::X2;
        break;
    default: break;
    }
    switch (message) {
    case WM_LBUTTONDOWN: case WM_RBUTTONDOWN: case WM_MBUTTONDOWN: case WM_XBUTTONDOWN:
        event.kind = MouseKind::Down;
        break;
    case WM_LBUTTONUP: case WM_RBUTTONUP: case WM_MBUTTONUP: case WM_XBUTTONUP:
        event.kind = MouseKind::Up;
        break;
    case WM_MOUSEWHEEL: case WM_MOUSEHWHEEL: event.kind = MouseKind::Scroll; break;
    default: break;
    }
    return event;
}

INPUT buttonInput(MouseButton button, bool release) noexcept {
    INPUT input{};
    input.type = INPUT_MOUSE;
    input.mi.dwExtraInfo = replayTag;
    if (button == MouseButton::Middle) {
        input.mi.dwFlags = release ? MOUSEEVENTF_MIDDLEUP : MOUSEEVENTF_MIDDLEDOWN;
    } else {
        input.mi.dwFlags = release ? MOUSEEVENTF_XUP : MOUSEEVENTF_XDOWN;
        input.mi.mouseData = button == MouseButton::X1 ? XBUTTON1 : XBUTTON2;
    }
    return input;
}

}

thread_local MouseHook* MouseHook::current_ = nullptr;

LPARAM packPoint(POINT point) noexcept {
    return static_cast<LPARAM>(static_cast<std::uint32_t>(point.x) |
        (static_cast<std::uint64_t>(static_cast<std::uint32_t>(point.y)) << 32));
}

POINT unpackPoint(LPARAM value) noexcept {
    return {static_cast<LONG>(value), static_cast<LONG>(static_cast<std::uint64_t>(value) >> 32)};
}

LPARAM packRelease(POINT point, ULONGLONG time) noexcept {
    return static_cast<LPARAM>(static_cast<std::uint32_t>(MAKELPARAM(point.x, point.y)) |
        (static_cast<std::uint64_t>(static_cast<std::uint32_t>(time)) << 32));
}

ReleaseMessage releaseMessage(LPARAM packed) noexcept {
    const auto value = static_cast<std::uint64_t>(packed);
    return {static_cast<WPARAM>((value & 0xFFFFFFFF00000000ULL) | 1), static_cast<LPARAM>(value & 0xFFFFFFFFULL)};
}

MouseHook::~MouseHook() { stop(); }

bool MouseHook::start(HWND receiver) {
    receiver_ = receiver;
    ready_.reset(CreateEventW(nullptr, TRUE, FALSE, nullptr));
    wake_.reset(CreateEventW(nullptr, FALSE, FALSE, nullptr));
    if (!ready_ || !wake_) return false;
    thread_ = std::thread([this] { run(); });
    return WaitForSingleObject(ready_.get(), INFINITE) == WAIT_OBJECT_0 && installed();
}

void MouseHook::stop() {
    if (!thread_.joinable()) return;
    stopping_ = true;
    SetEvent(wake_.get());
    thread_.join();
}

void MouseHook::configure(MouseButton button, unsigned hold, unsigned tolerance) noexcept {
    config_ = static_cast<unsigned>(button) | (hold << 3) | (tolerance << 13);
    configChanged_ = true;
    if (wake_) SetEvent(wake_.get());
}

void MouseHook::monitorRawInput() noexcept {
    if (!thread_.joinable()) return;
    const auto now = GetTickCount64();
    const auto event = lastEvent_.load();
    if (event != rawLastHook_ || !rawStallStart_) {
        rawLastHook_ = event;
        rawStallStart_ = now;
        rawStalls_ = 0;
        return;
    }
    const auto patience = stallTime << std::min(rawStalls_, maxStallShift);
    if (now - rawStallStart_ < patience || now - event < patience) return;
    rawStallStart_ = now;
    ++rawStalls_;
    reinstall_ = true;
    SetEvent(wake_.get());
}

void MouseHook::accept(WPARAM id, bool instant) noexcept {
    if (threadId_ && instant) PostThreadMessageW(threadId_, answerMessage, id, targetInstant);
}

void MouseHook::result(WPARAM id, bool visible) noexcept {
    if (threadId_) PostThreadMessageW(threadId_, answerMessage, id, visible ? menuVisible : menuFailed);
}

void MouseHook::onAnswer(WPARAM id, LPARAM answer) noexcept {
    if (id != captureId_) return;
    if (answer == targetInstant) {
        detector_.setInstant(true);
    } else if (answer == menuVisible) {
        menuDue_ = 0;
        capture_.confirmMenu();
    } else {
        cancel();
    }
}

LRESULT CALLBACK MouseHook::callback(int code, WPARAM message, LPARAM data) noexcept {
    if (code == HC_ACTION && current_ && current_->onMouse(message, *reinterpret_cast<const MSLLHOOKSTRUCT*>(data))) return 1;
    return CallNextHookEx(nullptr, code, message, data);
}

bool MouseHook::onMouse(WPARAM message, const MSLLHOOKSTRUCT& input) noexcept {
    const auto now = GetTickCount64();
    lastEvent_.store(now, std::memory_order_relaxed);
    if (input.dwExtraInfo == replayTag || (input.flags & LLMHF_INJECTED)) return false;
    auto event = mouseEvent(message, input);
    event.time = now;
    const unsigned mask = 1U << static_cast<unsigned>(event.button);
    const unsigned previousButtons = downButtons_;
    if (event.kind == MouseKind::Down) downButtons_ |= mask;
    if (event.kind == MouseKind::Up) downButtons_ &= ~mask;

    if (capture_.active() && event.button == capturedButton_ && event.kind == MouseKind::Up) {
        if (!capture_.held()) return false;
        if (capture_.recovering() || cancelledMenu_) {
            if (cancelledMenu_) capture_.releaseCancelledMenu();
            else capture_.release();
            SetEvent(wake_.get());
            return true;
        }
        if (holdDue_ && event.time >= holdDue_) {
            apply(detector_.onEvent({MouseKind::Deadline, MouseButton::None, event.time}), input.pt, event.time);
        }
    }
    if (capture_.active() && !capture_.held() && event.kind == MouseKind::Down && event.button == capturedButton_) {
        capture_.press();
        cancel();
        SetEvent(wake_.get());
        return true;
    }
    if (capture_.recovering() || cancelledMenu_) return false;
    if (!capture_.active() && event.kind == MouseKind::Down && event.button == button_) {
        const DWORD process = processAt(input.pt);
        const auto verdict = process ? verdicts_.find(process) : Verdict::Excluded;
        event.excluded = previousButtons != 0 || configChanged_.load() || stopping_.load() || verdict == Verdict::Excluded;
        event.instant = verdict == Verdict::Instant;
        if (process && verdict == Verdict::Excluded) PostMessageW(receiver_, mouseTargetMessage, process, 0);
    }
    const auto decision = detector_.onEvent(event);
    apply(decision, input.pt, event.time);
    return decision.swallow;
}

void MouseHook::apply(GestureDecision decision, POINT point, ULONGLONG now) noexcept {
    switch (decision.command) {
    case GestureCommand::None: return;
    case GestureCommand::Prewarm:
        ++captureId_;
        capturedButton_ = button_;
        origin_ = point;
        capture_.begin();
        late_ = false;
        holdDue_ = now + holdMs_;
        menuDue_ = holdDue_ + menuGrace;
        break;
    case GestureCommand::Show:
        capture_.show();
        holdDue_ = 0;
        late_ = true;
        break;
    case GestureCommand::Release:
        release_ = packRelease(point, now);
        capture_.release();
        if (menuDue_) menuDue_ = std::min(menuDue_, now + releaseGrace);
        break;
    case GestureCommand::ReplayClick:
        capture_.release();
        cancel();
        break;
    case GestureCommand::Cancel: case GestureCommand::ReplayDown:
        cancel();
        break;
    }
    SetEvent(wake_.get());
}

void MouseHook::cancel() noexcept {
    if (!capture_.active()) return;
    resetGesture();
    cancelledMenu_ = capture_.visible() && capture_.held();
    capture_.cancel();
}

void MouseHook::resetGesture() noexcept {
    holdDue_ = menuDue_ = 0;
    detector_ = WheelHoldDetector(button_, holdMs_, appliedConfig_ >> 13);
}

void MouseHook::swallowRelease() noexcept {
    cancelledMenu_ = capture_.active() && capture_.held() && !capture_.recovering();
}

void MouseHook::replay(CaptureWork work, ULONGLONG now) noexcept {
    if (replayDue_ && now < replayDue_) return;
    if (late_ && work.replayDown) {
        POINT pointer{};
        if (!GetCursorPos(&pointer) || !withinTolerance(origin_.x, origin_.y, pointer.x, pointer.y, appliedConfig_ >> 13)) {
            capture_.dropClick();
            swallowRelease();
            work = capture_.takeWork();
        }
    }
    std::array<INPUT, 8> inputs{};
    UINT count = 0;
    if (work.replayDown) inputs[count++] = buttonInput(capturedButton_, false);
    if (work.replayUp) inputs[count++] = buttonInput(capturedButton_, true);
    const UINT first = count;
    for (unsigned i = 0; i < work.replayNext && count < inputs.size(); ++i) {
        inputs[count++] = buttonInput(capturedButton_, work.nextIsUp != (i % 2 != 0));
    }
    const UINT sent = count ? SendInput(count, inputs.data(), sizeof(INPUT)) : 0;
    const DWORD error = sent == count ? ERROR_SUCCESS : GetLastError();
    capture_.recordReplay(work.replayDown && sent >= 1, work.replayUp && sent >= first, sent > first ? sent - first : 0);
    if (sent == count) {
        replayAttempts_ = 0;
        replayDue_ = capture_.recovering() ? now + 1 : 0;
        return;
    }
    if (++replayAttempts_ < replayLimit && !stopping_.load()) {
        replayDue_ = now + replayRetry;
        return;
    }
    if (replayAttempts_ == replayLimit || stopping_.load()) PostMessageW(receiver_, mouseErrorMessage, 1, error);
    if (capture_.buttonSentDown() && !stopping_.load()) {
        replayDue_ = now + stuckButtonRetry;
        return;
    }
    capture_.abandon();
    swallowRelease();
    replayAttempts_ = 0;
    replayDue_ = 0;
}

void MouseHook::dispatch(ULONGLONG now) noexcept {
    if (holdDue_ && now >= holdDue_) apply(detector_.onEvent({MouseKind::Deadline, MouseButton::None, now}), origin_, now);
    if (menuDue_ && now >= menuDue_) cancel();
    auto work = capture_.takeWork();
    if ((work.prewarm && !PostMessageW(receiver_, mousePrewarmMessage, captureId_, packPoint(origin_))) ||
        (work.show && !PostMessageW(receiver_, mouseShowMessage, captureId_, 0))) {
        cancel();
        work = capture_.takeWork();
    }
    if (work.release) PostMessageW(receiver_, mouseReleaseMessage, captureId_, std::exchange(release_, 0));
    if (work.cancel) PostMessageW(receiver_, mouseCancelMessage, captureId_, 0);
    if (work.replayDown || work.replayUp || work.replayNext) replay(work, now);
    if (!capture_.active()) cancelledMenu_ = false;
}

void MouseHook::install() noexcept {
    if (hook_) UnhookWindowsHookEx(hook_);
    hook_ = SetWindowsHookExW(WH_MOUSE_LL, callback, GetModuleHandleW(nullptr), 0);
    installed_ = hook_ != nullptr;
    if (!hook_ && !installFailed_) PostMessageW(receiver_, mouseErrorMessage, 0, GetLastError());
    installFailed_ = !hook_;
}

void MouseHook::run() noexcept {
    current_ = this;
    threadId_ = GetCurrentThreadId();
    MSG message{};
    PeekMessageW(&message, nullptr, WM_USER, WM_USER, PM_NOREMOVE);
    if (!SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST)) {
        PostMessageW(receiver_, mouseErrorMessage, 0, GetLastError());
    }
    install();
    SetEvent(ready_.get());
    const HANDLE wake = wake_.get();
    while (!stopping_.load()) {
        if (configChanged_.exchange(false)) {
            const unsigned config = config_.load();
            cancel();
            appliedConfig_ = config;
            button_ = static_cast<MouseButton>(config & 7U);
            holdMs_ = (config >> 3) & holdMask;
            detector_ = WheelHoldDetector(button_, holdMs_, config >> 13);
        }
        if (reinstall_.exchange(false)) {
            if (capture_.active() && capture_.held() && capturedButton_ != MouseButton::None) {
                const int key = capturedButton_ == MouseButton::Middle ? VK_MBUTTON :
                    capturedButton_ == MouseButton::X1 ? VK_XBUTTON1 : VK_XBUTTON2;
                if (GetAsyncKeyState(key) >= 0) {
                    resetGesture();
                    capture_.loseRelease();
                }
            }
            cancel();
            downButtons_ = 0;
            install();
        }
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
            if (message.message == answerMessage) onAnswer(message.wParam, message.lParam);
        }
        const auto now = GetTickCount64();
        dispatch(now);
        DWORD timeout = INFINITE;
        for (const auto due : {holdDue_, menuDue_, replayDue_}) {
            if (due) timeout = std::min(timeout, due > now ? static_cast<DWORD>(due - now) : 0UL);
        }
        if (MsgWaitForMultipleObjectsEx(1, &wake, timeout, QS_ALLINPUT, MWMO_INPUTAVAILABLE) == WAIT_FAILED) break;
    }
    cancel();
    replayDue_ = 0;
    dispatch(GetTickCount64());
    if (hook_) UnhookWindowsHookEx(hook_);
    installed_ = false;
    current_ = nullptr;
}

}
