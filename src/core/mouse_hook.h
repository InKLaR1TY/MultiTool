#pragma once

#include "capture.h"
#include "verdicts.h"
#include "win_handle.h"

#include <atomic>
#include <thread>

namespace mt::core {

inline constexpr UINT mouseTargetMessage = WM_APP + 1;
inline constexpr UINT mousePrewarmMessage = WM_APP + 2;
inline constexpr UINT mouseShowMessage = WM_APP + 3;
inline constexpr UINT mouseReleaseMessage = WM_APP + 4;
inline constexpr UINT mouseCancelMessage = WM_APP + 5;
inline constexpr UINT mouseErrorMessage = WM_APP + 6;

LPARAM packPoint(POINT point) noexcept;
POINT unpackPoint(LPARAM value) noexcept;

struct ReleaseMessage {
    WPARAM command;
    LPARAM point;
};

LPARAM packRelease(POINT point, ULONGLONG time) noexcept;
ReleaseMessage releaseMessage(LPARAM packed) noexcept;

class MouseHook {
public:
    ~MouseHook();
    bool start(HWND receiver);
    void stop();
    void configure(MouseButton button, unsigned hold, unsigned tolerance) noexcept;
    void learn(DWORD process, Verdict verdict) noexcept { verdicts_.store(process, verdict); }
    void forget() noexcept { verdicts_.clear(); }
    void monitorRawInput() noexcept;
    void accept(WPARAM id, bool instant) noexcept;
    void result(WPARAM id, bool visible) noexcept;
    bool installed() const noexcept { return installed_.load(); }

private:
    static LRESULT CALLBACK callback(int code, WPARAM message, LPARAM data) noexcept;
    bool onMouse(WPARAM message, const MSLLHOOKSTRUCT& input) noexcept;
    void onAnswer(WPARAM id, LPARAM answer) noexcept;
    void apply(GestureDecision decision, POINT point, ULONGLONG now) noexcept;
    void run() noexcept;
    void dispatch(ULONGLONG now) noexcept;
    void replay(CaptureWork work, ULONGLONG now) noexcept;
    void swallowRelease() noexcept;
    void install() noexcept;
    void cancel() noexcept;
    void resetGesture() noexcept;

    static thread_local MouseHook* current_;
    HWND receiver_ = nullptr;
    DWORD threadId_ = 0;
    WinHandle ready_;
    WinHandle wake_;
    std::thread thread_;
    HHOOK hook_ = nullptr;
    std::atomic<bool> installed_ = false;
    std::atomic<bool> stopping_ = false;
    std::atomic<bool> reinstall_ = false;
    std::atomic<unsigned> config_ = 0;
    std::atomic<bool> configChanged_ = false;
    VerdictTable verdicts_;
    std::atomic<ULONGLONG> lastEvent_ = 0;
    ULONGLONG rawStallStart_ = 0;
    ULONGLONG rawLastHook_ = 0;
    unsigned rawStalls_ = 0;
    bool installFailed_ = false;

    unsigned appliedConfig_ = 0;
    unsigned holdMs_ = 180;
    unsigned downButtons_ = 0;
    MouseButton button_ = MouseButton::None;
    MouseButton capturedButton_ = MouseButton::None;
    WheelHoldDetector detector_;
    Capture capture_;
    bool cancelledMenu_ = false;
    WPARAM captureId_ = 0;
    POINT origin_{};
    LPARAM release_ = 0;
    ULONGLONG holdDue_ = 0;
    ULONGLONG menuDue_ = 0;
    ULONGLONG replayDue_ = 0;
    unsigned replayAttempts_ = 0;
    bool late_ = false;
};

}
