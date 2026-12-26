#include "platform_internal.h"

#include <algorithm>
#include <optional>

namespace mt::platform {
namespace {

constexpr auto lateRestoreBudget = 5s;
constexpr auto probeWait = 250ms;
constexpr auto readSettle = 50ms;
constexpr auto evidenceWait = 500ms;
constexpr auto otherReaderQuiet = 1000ms;
constexpr auto unreadQuiet = 1500ms;
constexpr auto lateCopyQuiet = 500ms;
constexpr auto indirectQuiet = 5000ms, userCopyDelay = 1000ms;
constexpr auto pollStep = 4ms;

bool handlesKeysElsewhere(FocusTarget target) {
    for (const auto window : {target.focus, target.window}) {
        wchar_t name[64]{};
        const std::wstring_view type(name, static_cast<std::size_t>(
            GetClassNameW(window, name, static_cast<int>(std::size(name)))));
        if (type.starts_with(L"Chrome_") || type.starts_with(L"Mozilla")) return true;
    }
    return false;
}

class ProcessWatch {
public:
    explicit ProcessWatch(DWORD process) : handle_(OpenProcess(SYNCHRONIZE, FALSE, process)) {}
    bool gone() const { return handle_ && WaitForSingleObject(handle_.get(), 0) == WAIT_OBJECT_0; }

private:
    WinHandle handle_;
};

class QuietTime {
public:
    void reset() { since_.reset(); }
    bool lasted(FocusTarget target, std::chrono::milliseconds length) {
        responsive_ = answers(target, probeWait);
        if (!responsive_) {
            since_.reset();
            return false;
        }
        if (!since_) since_ = Clock::now();
        return Clock::now() - *since_ >= length;
    }
    bool responsive() const { return responsive_; }

private:
    std::optional<Deadline> since_;
    bool responsive_ = false;
};

enum class Evidence { Unknown, Unchanged, Replaced };

Evidence compareSelection(FocusTarget target, const Selection& before) {
    if (!before.knownSelection || before.text.empty()) return Evidence::Unknown;
    const auto current = inspectSelection(target, Clock::now() + evidenceWait);
    if (!current.knownSelection || current.element != before.element) return Evidence::Unknown;
    return current.text == before.text ? Evidence::Unchanged : Evidence::Replaced;
}

}

void shortPause() {
    static thread_local const WinHandle timer(CreateWaitableTimerExW(nullptr, nullptr,
        CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS));
    LARGE_INTEGER due{};
    due.QuadPart = -20000;
    if (!timer || !SetWaitableTimer(timer.get(), &due, 0, nullptr, nullptr, FALSE) ||
        WaitForSingleObject(timer.get(), 100) != WAIT_OBJECT_0) Sleep(2);
}

bool answers(FocusTarget target, std::chrono::milliseconds wait) {
    const auto window = IsWindow(target.focus) ? target.focus : target.window;
    return !IsWindow(window) || SendMessageTimeoutW(window, WM_NULL, 0, 0, SMTO_ABORTIFHUNG | SMTO_ERRORONEXIT,
        static_cast<UINT>(wait.count()), nullptr);
}

PasteProof awaitPaste(FocusTarget target, PasteClipboard& paste, const Selection& before,
    std::chrono::milliseconds patience) {
    const ProcessWatch process(target.process);
    const bool indirect = handlesKeysElsewhere(target);
    auto limit = Clock::now() + patience;
    std::optional<Deadline> readAt;
    QuietTime quiet;
    for (;;) {
        paste.pump(pollStep);
        if (paste.paused()) {
            quiet.reset();
            limit = (std::max)(limit, Clock::now() + unreadQuiet);
            continue;
        }
        const bool changed = paste.refreshSequence() == ClipboardStatus::Changed;
        const auto reader = paste.reader();
        if (changed) return reader == PasteReader::None ? PasteProof::Replaced : PasteProof::Read;
        if (reader != PasteReader::None && !readAt) readAt = Clock::now();
        const auto evidence = readAt ? compareSelection(target, before) : Evidence::Unknown;
        const bool settled = readAt && reader == PasteReader::Target &&
            Clock::now() - *readAt >= (evidence == Evidence::Unchanged ? evidenceWait : readSettle);
        if ((evidence == Evidence::Replaced || settled) && answers(target, probeWait)) return PasteProof::Read;
        if (process.gone()) return PasteProof::Gone;
        const bool presumed = readAt && evidence != Evidence::Unchanged;
        const auto needed = indirect ? indirectQuiet : presumed ? otherReaderQuiet : unreadQuiet;
        if (quiet.lasted(target, needed) && (presumed || !indirect)) {
            return presumed ? PasteProof::Read : PasteProof::Answered;
        }
        if (Clock::now() < limit) continue;
        if (reader == PasteReader::Target) return PasteProof::Read;
        return quiet.responsive() && !indirect ? PasteProof::Answered : PasteProof::Unproven;
    }
}

ClipboardStatus restoreFor(std::chrono::milliseconds budget, ClipboardSnapshot& snapshot, PasteClipboard& window,
    DWORD owned) {
    const bool published = window.sequence() != 0;
    auto deadline = Clock::now() + budget;
    for (;;) {
        if (window.paused()) {
            deadline = (std::max)(deadline, Clock::now() + 1s);
        } else {
            const auto status = snapshot.restoreIfOwned(window.window(), published ? window.sequence() : owned);
            if (status == ClipboardStatus::Ok) window.forget();
            if (status != ClipboardStatus::Busy || Clock::now() >= deadline) return status;
        }
        window.pump(5ms);
    }
}

Handover::~Handover() {
    auto sequence = sequence_;
    for (const auto window : windows_) {
        SendMessageTimeoutW(window, resumeMessage, reinterpret_cast<WPARAM>(requester_), static_cast<LPARAM>(sequence),
            SMTO_ERRORONEXIT, 2000, nullptr);
        if (sequence) sequence = GetClipboardSequenceNumber();
    }
    for (const auto window : unanswered_) {
        SendNotifyMessageW(window, resumeMessage, reinterpret_cast<WPARAM>(requester_), static_cast<LPARAM>(sequence));
    }
}

bool Handover::acquire(HWND requester, DWORD targetProcess, Deadline deadline) {
    requester_ = requester;
    for (;;) {
        bool ready = true;
        const auto owner = GetClipboardOwner();
        for (HWND window = nullptr; (window = FindWindowExW(HWND_MESSAGE, window, clipboardClass, nullptr)) != nullptr;) {
            if (window == requester || std::ranges::find(windows_, window) != windows_.end()) continue;
            DWORD_PTR answer = 0;
            const bool answered = SendMessageTimeoutW(window, pauseMessage, targetProcess, reinterpret_cast<LPARAM>(requester),
                SMTO_ERRORONEXIT, 100, &answer) != 0;
            if (!answered) unanswered_.push_back(window);
            if (answered && answer == pauseAccepted) {
                std::erase(unanswered_, window);
                windows_.insert(window == owner ? windows_.begin() : windows_.end(), window);
            } else if (IsWindow(window) && (!answered || answer == pauseLater)) {
                ready = false;
                break;
            }
        }
        if (ready) {
            sequence_ = GetClipboardSequenceNumber();
            return true;
        }
        if (Clock::now() >= deadline) return false;
        Sleep(10);
    }
}

UserInput classifyInput(std::span<const int> pressed) {
    const auto has = [&](std::initializer_list<int> keys) { return std::ranges::find_first_of(pressed, keys) != pressed.end(); };
    if ((has({VK_CONTROL}) && has({'C', 'X', VK_INSERT})) || (has({VK_SHIFT}) && has({VK_DELETE}))) return UserInput::Copy;
    return has({VK_LBUTTON, VK_RBUTTON, VK_RETURN, VK_MENU, VK_APPS, VK_F10}) ? UserInput::Other : UserInput::None;
}

std::jthread guardLateCopy(ClipboardSnapshot snapshot, FocusTarget target, DWORD expected, Handover handover,
    std::chrono::milliseconds patience, UserInput (*userInput)(FocusTarget)) {
    std::promise<void> ready;
    auto started = ready.get_future();
    std::jthread worker([snapshot = std::move(snapshot), target, expected, handover = std::move(handover),
        ready = std::move(ready), patience, userInput]() mutable {
        Handover paused(std::move(handover));
        PasteClipboard window(target.process);
        window.yield();
        if (userInput) userInput(target);
        bool copied = false;
        std::optional<Clock::time_point> touched;
        ready.set_value();
        const ProcessWatch process(target.process);
        const auto needed = handlesKeysElsewhere(target) ? indirectQuiet : lateCopyQuiet;
        auto limit = Clock::now() + patience;
        QuietTime quiet;
        try {
            for (;;) {
                window.pump(10ms);
                const auto input = userInput ? userInput(target) : UserInput::None;
                if (window.paused()) {
                    quiet.reset();
                    limit = (std::max)(limit, Clock::now() + lateCopyQuiet);
                    continue;
                }
                copied = copied || input == UserInput::Copy;
                if (input != UserInput::None) touched = Clock::now();
                const auto current = GetClipboardSequenceNumber();
                if (const auto resumed = window.takeResumed(); resumed && resumed == current) {
                    expected = current;
                    paused.left(expected);
                }
                if (current != expected) {
                    const auto owner = clipboardOwnerProcess();
                    paused.left(0);
                    if (owner != target.process && (owner || GetForegroundWindow() != target.window)) return;
                    if (copied || (touched && Clock::now() - *touched < userCopyDelay)) return;
                    const auto status = restoreFor(lateRestoreBudget, snapshot, window, current);
                    if (status == ClipboardStatus::Changed) continue;
                    if (status != ClipboardStatus::Ok) return;
                    expected = snapshot.sequence();
                    paused.left(expected);
                }
                if (process.gone() || quiet.lasted(target, needed) || Clock::now() >= limit) return;
            }
        } catch (...) {
            return;
        }
    });
    started.wait();
    return worker;
}

}
