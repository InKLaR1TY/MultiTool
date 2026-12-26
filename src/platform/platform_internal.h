#pragma once

#include "platform.h"

#include <array>
#include <atomic>
#include <future>
#include <span>
#include <thread>
#include <utility>

namespace mt::platform {

using Clock = std::chrono::steady_clock;
using Deadline = Clock::time_point;
using namespace std::chrono_literals;

inline constexpr int textLimit = 10 * 1024 * 1024;
inline constexpr int wordLimit = 256;

template<class Function>
auto queryUntil(Deadline deadline, Function query) -> std::optional<std::invoke_result_t<Function>> {
    using Result = std::invoke_result_t<Function>;
    static std::atomic_flag active;
    if (Clock::now() >= deadline) return {};
    while (active.test_and_set()) {
        if (Clock::now() >= deadline) return {};
        std::this_thread::sleep_for(1ms);
    }
    std::future<Result> result;
    try {
        std::packaged_task<Result()> task([query = std::move(query)]() mutable {
            struct Clear {
                ~Clear() { active.clear(); }
            } clear;
            return query();
        });
        result = task.get_future();
        std::thread(std::move(task)).detach();
    } catch (const std::exception&) {
        active.clear();
        return {};
    }
    try {
        if (result.wait_until(deadline) == std::future_status::ready && Clock::now() < deadline) {
            return result.get();
        }
    } catch (const std::exception&) {
        return {};
    }
    return {};
}

struct Selection {
    bool password = false;
    bool terminal = false;
    bool editable = true;
    bool knownSelection = false;
    bool identified = false;
    bool caretShown = false;
    bool list = false;
    bool cells = false;
    bool multiple = false;
    bool objects = false;
    bool tooLarge = false;
    std::string text;
    std::vector<int> element;
    int caret = -1;
    std::string preceding;
};

Selection inspectSelection(FocusTarget target, Deadline deadline, int preceding = 0, bool page = false);
bool isNativeEdit(HWND window);
bool isTerminalWindow(HWND window);
bool ownsElement(FocusTarget target, DWORD elementProcess, HWND elementWindow);

void shortPause();
bool answers(FocusTarget target, std::chrono::milliseconds wait);
std::wstring lastWord(std::wstring_view before);
bool isBreak(wchar_t character);

enum class ElementKind { Ordinary, Terminal, HiddenSelection };
ElementKind elementKind(std::wstring_view className);
bool canAccess(DWORD process);
bool waitForReplacement(DWORD milliseconds);
std::wstring processName(DWORD process);

enum class Chord { Copy, CopyFallback, Paste, LastWord, Collapse, Delete, SelectLeft, SelectRight, Left };
using KeyState = std::array<bool, 8>;
KeyState pressedModifiers();
std::vector<INPUT> chordInputs(Chord chord, unsigned count, KeyState held, ULONG_PTR tag);
std::vector<INPUT> releasePartial(const std::vector<INPUT>& inputs, std::size_t sent);
bool injectChord(Chord chord, unsigned count, ULONG_PTR tag);

struct ClipboardText {
    ClipboardStatus status = ClipboardStatus::Busy;
    DWORD sequence = 0;
    std::optional<std::string> text;
    bool wholeLine = false;
    bool objects = false;
    bool tooLarge = false;
};

ClipboardText readCopiedText(DWORD previous, DWORD process);
DWORD clipboardOwnerProcess();
bool htmlHasObjects(std::string_view html);
bool rtfHasObjects(std::string_view rtf);

enum class PasteReader { None, Target, Other };
inline constexpr wchar_t clipboardClass[] = L"MultiTool.Platform.Clipboard";
inline constexpr UINT pauseMessage = WM_APP + 1;
inline constexpr UINT resumeMessage = WM_APP + 2;
inline constexpr LRESULT pauseAccepted = 1;
inline constexpr LRESULT pauseLater = 2;

class PasteClipboard {
public:
    explicit PasteClipboard(DWORD targetProcess);
    ~PasteClipboard();
    PasteClipboard(const PasteClipboard&) = delete;
    PasteClipboard& operator=(const PasteClipboard&) = delete;
    HWND window() const { return window_; }
    DWORD sequence() const { return sequence_; }
    PasteReader reader() const { return reader_; }
    ClipboardStatus publish(std::wstring_view text, DWORD expected);
    ClipboardStatus refreshSequence();
    void expectPaste();
    void forget();
    void yield() { yielding_ = true; }
    bool paused();
    DWORD takeResumed() { return std::exchange(resumed_, 0); }
    void pump(std::chrono::milliseconds wait);

private:
    static LRESULT CALLBACK procedure(HWND, UINT, WPARAM, LPARAM);
    LRESULT pause(DWORD targetProcess, HWND pauser);
    void resume(HWND pauser, DWORD sequence);
    void republish();
    void render(bool all);
    HWND window_ = nullptr;
    HGLOBAL text_ = nullptr;
    std::wstring value_;
    std::vector<std::pair<HWND, WinHandle>> pausers_;
    DWORD targetProcess_ = 0;
    DWORD sequence_ = 0;
    DWORD republish_ = 0;
    DWORD resumed_ = 0;
    PasteReader reader_ = PasteReader::None;
    bool yielding_ = false;
    bool held_ = false;
    bool lost_ = false;
};

class Handover {
public:
    Handover() = default;
    Handover(Handover&& other) noexcept
        : windows_(std::exchange(other.windows_, {})), unanswered_(std::exchange(other.unanswered_, {})),
          requester_(other.requester_), sequence_(other.sequence_) {}
    Handover& operator=(Handover&&) = delete;
    ~Handover();
    bool acquire(HWND requester, DWORD targetProcess, Deadline deadline);
    void left(DWORD sequence) { sequence_ = sequence; }

private:
    std::vector<HWND> windows_, unanswered_;
    HWND requester_ = nullptr;
    DWORD sequence_ = 0;
};

enum class PasteProof { Read, Answered, Gone, Replaced, Unproven };
PasteProof awaitPaste(FocusTarget target, PasteClipboard& paste, const Selection& before,
    std::chrono::milliseconds patience);
ClipboardStatus restoreFor(std::chrono::milliseconds budget, ClipboardSnapshot& snapshot, PasteClipboard& window,
    DWORD owned);
enum class UserInput { None, Other, Copy };
constexpr std::array watchedKeys{VK_LBUTTON, VK_RBUTTON, VK_RETURN, VK_MENU, VK_APPS, VK_F10, VK_CONTROL, VK_SHIFT,
    VK_INSERT, VK_DELETE, static_cast<int>('C'), static_cast<int>('X')};
UserInput classifyInput(std::span<const int> pressed);
std::jthread guardLateCopy(ClipboardSnapshot snapshot, FocusTarget target, DWORD expected, Handover handover,
    std::chrono::milliseconds patience, UserInput (*userInput)(FocusTarget));

struct ReplaceIo {
    bool (*focused)(FocusTarget);
    bool (*send)(FocusTarget, Chord, unsigned, ULONG_PTR);
    bool (*paste)(FocusTarget, HWND, ULONG_PTR, Deadline);
    UserInput (*userInput)(FocusTarget) = nullptr;
};

ReplaceOutcome replace(FocusTarget target, const TextTransform& transform, const ReplaceOptions& options,
    const ReplaceIo& io);

}
