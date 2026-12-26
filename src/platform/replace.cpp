#include "platform_internal.h"
#include "undo.h"
#include "shared/settings.h"
#include "shared/strings.h"

#include <algorithm>

namespace mt {
namespace {

using namespace platform;

constexpr auto inspectBudget = 400ms;
constexpr auto probeBudget = 150ms;
constexpr auto copyBudget = 500ms;
constexpr auto snapshotBudget = 500ms;
constexpr auto firstCopyBudget = 250ms;
constexpr auto restoreBudget = 5s;
constexpr int wordParts = 16;
constexpr DWORD lockWait = 1000;

HANDLE replacementMutex() {
    wchar_t name[256]{};
    if (!GetUserObjectInformationW(GetProcessWindowStation(), UOI_NAME, name, sizeof(name), nullptr)) return nullptr;
    const auto qualified = L"Local\\MultiTool.Platform.Replace.v1." + std::wstring(name);
    return CreateMutexW(nullptr, FALSE, qualified.c_str());
}

struct SessionLock {
    WinHandle mutex{replacementMutex()};
    DWORD wait = mutex ? WaitForSingleObject(mutex.get(), lockWait) : WAIT_FAILED;
    explicit operator bool() const { return wait == WAIT_OBJECT_0 || wait == WAIT_ABANDONED; }
    ~SessionLock() { if (*this) ReleaseMutex(mutex.get()); }
};

class ClipboardTransaction {
public:
    ClipboardTransaction(ClipboardSnapshot snapshot, PasteClipboard& window, Handover& handover)
        : snapshot_(std::move(snapshot)), window_(window), handover_(handover) {}
    ~ClipboardTransaction() { restore(); }
    ClipboardTransaction(const ClipboardTransaction&) = delete;
    ClipboardTransaction& operator=(const ClipboardTransaction&) = delete;

    DWORD expected() const { return written.value_or(snapshot_.sequence()); }
    ClipboardStatus restore() {
        if (!written) return ClipboardStatus::Ok;
        const auto status = restoreFor(restoreBudget, snapshot_, window_, *std::exchange(written, std::nullopt));
        handover_.left(status == ClipboardStatus::Ok ? snapshot_.sequence() : 0);
        return status;
    }
    void leave() {
        written.reset();
        handover_.left(0);
    }
    ClipboardSnapshot release() { return std::move(snapshot_); }
    bool partial() const { return written && snapshot_.hasUnsupportedFormats(); }
    std::optional<DWORD> written;

private:
    ClipboardSnapshot snapshot_;
    PasteClipboard& window_;
    Handover& handover_;
};

ReplaceOutcome error(std::string_view key, std::string text = {}) {
    ReplaceOutcome result;
    result.text = std::move(text);
    result.errorKey = key;
    return result;
}

UserInput userInput(FocusTarget target) {
    std::vector<int> pressed;
    for (const int key : watchedKeys) if (GetAsyncKeyState(key)) pressed.push_back(key);
    DWORD process = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &process);
    return process == target.process ? classifyInput(pressed) : UserInput::None;
}

bool foregroundIs(FocusTarget target) {
    return IsWindow(target.focus) && GetForegroundWindow() == target.window &&
        captureFocusTarget(target.window) == target;
}

bool sendChord(FocusTarget target, Chord chord, unsigned count, ULONG_PTR tag) {
    if (!foregroundIs(target) || !SendMessageTimeoutW(target.focus, WM_NULL, 0, 0,
        SMTO_ABORTIFHUNG | SMTO_ERRORONEXIT, 40, nullptr)) return false;
    return foregroundIs(target) && injectChord(chord, count, tag);
}

bool pasteChord(FocusTarget target, HWND, ULONG_PTR tag, Deadline) {
    return sendChord(target, Chord::Paste, 1, tag);
}

std::optional<ClipboardSnapshot> takeSnapshot(Deadline deadline) {
    std::optional<ClipboardSnapshot> snapshot;
    do {
        snapshot = queryUntil(deadline, [] { return ClipboardSnapshot(nullptr); });
        if (!snapshot || snapshot->status() != ClipboardStatus::Busy) break;
        Sleep(5);
    } while (Clock::now() < deadline);
    return snapshot;
}

ClipboardText copyText(FocusTarget target, const ReplaceIo& io, const ReplaceOptions& options,
    Chord chord, DWORD expected, Deadline deadline) {
    if (Clock::now() >= deadline) return {ClipboardStatus::Busy, 0, {}};
    if (GetClipboardSequenceNumber() != expected) return {ClipboardStatus::Changed, 0, {}};
    if (!io.send(target, chord, 1, options.inputTag)) return {ClipboardStatus::Failed, 0, {}};
    do {
        if (GetClipboardSequenceNumber() != expected) {
            auto copy = queryUntil(deadline, [=] { return readCopiedText(expected, target.process); });
            if (copy && copy->status != ClipboardStatus::Busy) return std::move(*copy);
        }
        shortPause();
    } while (Clock::now() < deadline);
    return {};
}

bool sameElement(const Selection& before, const Selection& after) {
    return before.element.empty() || before.element == after.element;
}

std::wstring comparable(std::string_view text) {
    auto wide = utf8ToWide(text).value_or(L"");
    std::erase_if(wide, [](wchar_t character) {
        return character == L'\r' || character == L'\n' || character == L'\v';
    });
    std::ranges::replace(wide, L'\u00A0', L' ');
    return wide;
}

bool sameText(std::string_view left, std::string_view right) {
    return left == right || comparable(left) == comparable(right);
}

int lineFeedsAfterReturn(std::wstring_view text) {
    int count = 0;
    for (auto at = text.find(L"\r\n"); at != std::wstring_view::npos; at = text.find(L"\r\n", at + 2)) ++count;
    return count;
}

int caretUnits(FocusTarget target, std::wstring_view text) {
    return static_cast<int>(text.size()) - (isNativeEdit(target.focus) ? 0 : lineFeedsAfterReturn(text));
}

unsigned stepsLeft(std::wstring_view text) {
    const auto lowSurrogates = std::ranges::count_if(text, [](wchar_t character) {
        return character >= 0xDC00 && character <= 0xDFFF;
    });
    return static_cast<unsigned>(static_cast<std::ptrdiff_t>(text.size()) - lowSurrogates - lineFeedsAfterReturn(text));
}

bool oneLineWithBreak(std::string_view text) {
    return text.size() > 1 && text.find('\n') == text.size() - 1;
}

Selection inspectExpecting(FocusTarget target, const ReplaceIo& io, std::string_view text, Deadline deadline) {
    auto current = inspectSelection(target, deadline);
    while (current.knownSelection && !current.password && !sameText(current.text, text) && io.focused(target) &&
        Clock::now() < deadline) {
        shortPause();
        auto next = inspectSelection(target, deadline);
        if (!next.knownSelection && !next.password) break;
        current = std::move(next);
    }
    return current;
}

bool blank(std::wstring_view text) {
    return std::ranges::all_of(text, isBreak);
}

bool leavesLine(std::string_view text) { return text.find_first_of("\t\r\n\v\f") != text.npos; }

bool anchorMatches(FocusTarget target, const Selection& anchor, std::string_view after) {
    return anchor.caret >= 0 && !anchor.preceding.empty() && sameText(anchor.preceding, after) &&
        (isNativeEdit(target.focus) || !anchor.element.empty());
}

}

ReplaceOutcome replaceSelection(HWND window, const TextTransform& transform, ReplaceOptions options) {
    if (!window) window = GetForegroundWindow();
    const auto root = GetAncestor(window, GA_ROOT);
    DWORD process = 0;
    if (!GetWindowThreadProcessId(root, &process)) return error("error.platform.focus");
    if (!canAccess(process)) return error("error.platform.access");
    if (isTerminalWindow(root)) return error("error.platform.excluded");
    const auto target = options.expectedFocus ? options.expectedFocus : captureFocusTarget(window);
    if (!target || root != target.window || !foregroundIs(target)) {
        return error("error.platform.focus");
    }
    if (!canAccess(target.process)) return error("error.platform.access");
    if (options.excludedProcesses.isNull()) {
        options.excludedProcesses = Settings::load().root["text"]["exclude"];
    }
    if (isTerminalWindow(target.focus) || isExcludedProcess(processName(target.process), options.excludedProcesses)) {
        return error("error.platform.excluded");
    }
    return platform::replace(target, transform, options, {foregroundIs, sendChord, pasteChord, userInput});
}

void waitForCleanup(ReplaceOutcome& outcome) {
    if (outcome.cleanup.joinable()) outcome.cleanup.join();
}

namespace platform {
namespace {

class Replacement {
public:
    Replacement(FocusTarget target, const TextTransform& transform, const ReplaceOptions& options, const ReplaceIo& io)
        : target_(target), transform_(transform), options_(options), io_(io), window_(target.process) {}

    ReplaceOutcome run() {
        try {
            auto result = act();
            if (result.ok && options_.layoutFix && dispatched_) applyLayout(result);
            return result;
        } catch (...) {
            return finish(error("error.platform.unexpected"));
        }
    }

private:
    Deadline within(std::chrono::milliseconds budget) const { return (std::min)(deadline_, Clock::now() + budget); }

    ReplaceOutcome act() {
        if (!*lock_) return error("error.platform.busy");
        if (!io_.focused(target_)) return error("error.platform.focus");
        if (!window_.window()) return error("error.platform.clipboard_write");
        if (!handover_.acquire(window_.window(), target_.process, deadline_)) return error("error.platform.busy");
        deadline_ = Clock::now() + options_.budget;
        selection_ = inspectSelection(target_, within(inspectBudget), options_.layoutFix ? wordLimit : 0);
        if (const auto refusal = refuse(); !refusal.empty()) return error(refusal);
        source_ = selection_.text;
        if (options_.layoutFix) {
            if (const auto failure = findUndo(); !failure.empty()) return error(failure);
        }
        const bool wordNeeded = !undo_ && options_.layoutFix && source_.empty();
        if (wordNeeded) {
            if (!selection_.editable) return error("error.platform.read_only");
            if (selection_.knownSelection && selection_.caret >= 0) {
                const auto word = lastWord(utf8ToWide(selection_.preceding).value_or(L""));
                source_ = wideToUtf8(word).value_or("");
                if (source_.empty()) return error("error.platform.no_selection");
                stepsToSelect_ = stepsLeft(word);
            } else if (!selection_.identified && !selection_.caretShown) {
                return error("error.platform.no_selection");
            }
        }
        if (!selection_.editable && !source_.empty() && !undo_) return refuseWithText("error.platform.read_only");
        if (!selection_.editable && options_.insert) return error("error.platform.read_only");
        if (selection_.objects && !undo_ && !options_.insert) return refuseWithText("error.platform.objects");

        auto snapshot = takeSnapshot(within(snapshotBudget));
        if (!snapshot || snapshot->status() == ClipboardStatus::Busy) return error("error.platform.clipboard_busy");
        if (snapshot->status() != ClipboardStatus::Ok) return error("error.platform.clipboard_unsupported");
        clipboard_.emplace(std::move(*snapshot), window_, handover_);
        if (undo_) {
            source_ = undo_->after;
            stepsToSelect_ = undo_->left;
        } else if (source_.empty() && !options_.insert) {
            if (selection_.knownSelection && !options_.layoutFix) return finish(error("error.platform.no_selection"));
            const auto failure = options_.layoutFix ? copyLastWord() : copySelection();
            if (!failure.empty()) return finish(error(failure));
            if (source_.empty()) return finish(error("error.platform.no_selection"));
        }
        if (!selection_.editable) return finish(refuseWithText("error.platform.read_only"));
        if (copiedObjects_ && !options_.insert) return finish(refuseWithText("error.platform.objects"));
        return convert();
    }

    std::string_view refuse() const {
        if (selection_.password) return "error.platform.password";
        if (selection_.terminal) return "error.platform.excluded";
        if (selection_.multiple) return "error.platform.multiple";
        if (selection_.tooLarge) return "error.platform.too_large";
        if (selection_.cells && options_.layoutFix) return "error.platform.cells";
        if (selection_.list && selection_.text.empty()) return "error.platform.no_selection";
        return {};
    }

    std::string_view findUndo() {
        undo_ = takeLayoutUndo(target_);
        if (!undo_) return {};
        const auto after = utf8ToWide(undo_->after);
        if (!after || after->size() > textLimit) return "error.platform.undo";
        const auto anchor = inspectSelection(target_, within(inspectBudget), caretUnits(target_, *after));
        if (!anchor.knownSelection) return "error.platform.undo";
        if (anchor.caret != undo_->caret || anchor.element != undo_->element ||
            !anchorMatches(target_, anchor, undo_->after)) undo_.reset();
        return {};
    }

    std::optional<std::string> transformed() const {
        try {
            if (transform_) return transform_(source_);
        } catch (...) {
            return {};
        }
        return {};
    }

    ReplaceOutcome refuseWithText(std::string_view key) const {
        auto text = transformed();
        return text ? error(key, std::move(*text)) : error("error.platform.transform");
    }

    std::optional<ClipboardText> adoptLateCopy() {
        const auto expected = clipboard_->expected();
        if (GetClipboardSequenceNumber() == expected) return {};
        const auto process = target_.process;
        auto late = queryUntil(Clock::now() + probeBudget, [=] { return readCopiedText(expected, process); });
        if (!late || late->status != ClipboardStatus::Ok) return {};
        clipboard_->written = late->sequence;
        if (late->wholeLine) late->text.reset();
        return late;
    }

    ClipboardText copyOnce(Chord chord, std::chrono::milliseconds wait) {
        auto copied = copyText(target_, io_, options_, chord, clipboard_->expected(), within(wait));
        copyPending_ = copied.status == ClipboardStatus::Busy ||
            (copyPending_ && copied.status != ClipboardStatus::Ok);
        if (copied.status == ClipboardStatus::Ok) clipboard_->written = copied.sequence;
        if (copied.wholeLine) copied.text.reset();
        return copied;
    }

    ClipboardText copy(std::chrono::milliseconds wait, bool fallback) {
        const bool twice = fallback && selection_.identified;
        auto copied = copyOnce(Chord::Copy, twice ? firstCopyBudget : wait);
        if (!twice || copied.status != ClipboardStatus::Busy) return copied;
        if (auto late = adoptLateCopy()) {
            copyPending_ = false;
            return std::move(*late);
        }
        copied = copyOnce(Chord::CopyFallback, wait);
        copyPending_ = true;
        return copied;
    }

    static std::string_view failure(const ClipboardText& copied) {
        if (copied.status == ClipboardStatus::Changed) return "error.platform.clipboard_changed";
        if (copied.status == ClipboardStatus::Failed) return "error.platform.input";
        return copied.tooLarge ? "error.platform.too_large" : "";
    }

    std::string_view copySelection() {
        auto copied = copy(copyBudget, true);
        if (const auto key = failure(copied); !key.empty()) return key;
        source_ = copied.text.value_or("");
        copiedObjects_ = copied.objects;
        return {};
    }

    bool press(Chord chord, unsigned count = 1) { return io_.send(target_, chord, count, options_.inputTag); }

    std::string_view copyLastWord() {
        bool probeUnanswered = false;
        if (!selection_.knownSelection) {
            auto copied = copy(probeBudget, false);
            if (const auto key = failure(copied); !key.empty()) return key;
            if (copyPending_) {
                if (auto late = adoptLateCopy()) {
                    copied = std::move(*late);
                    copyPending_ = false;
                }
            }
            probeUnanswered = copyPending_;
            if (copied.text && !copied.text->empty() && !oneLineWithBreak(*copied.text)) {
                source_ = *copied.text;
                copiedObjects_ = copied.objects;
                return {};
            }
        }
        if (GetClipboardSequenceNumber() != clipboard_->expected()) return "error.platform.clipboard_changed";
        if (!io_.focused(target_)) return "error.platform.focus";
        if (!press(Chord::LastWord)) return "error.platform.input";
        selectedLeft_ = true;
        const auto copied = copy(copyBudget, true);
        if (const auto key = failure(copied); !key.empty()) return key;
        auto word = copied.text.value_or("");
        if (word.empty()) {
            if (answers(target_, probeBudget)) selectedLeft_ = false;
            return "error.platform.no_selection";
        }
        if (probeUnanswered) {
            const auto confirmed = copy(copyBudget, false);
            if (confirmed.status != ClipboardStatus::Ok || confirmed.text != copied.text) {
                const auto lateLimit = Clock::now() + copyBudget;
                while (Clock::now() < lateLimit) {
                    adoptLateCopy();
                    shortPause();
                }
                return "error.platform.timeout";
            }
        }
        if (const auto key = extendWord(word); !key.empty()) return key;
        if (leavesLine(word) || blank(utf8ToWide(word).value_or(L""))) return "error.platform.no_selection";
        source_ = std::move(word);
        copiedObjects_ = false;
        return {};
    }

    std::string_view extendWord(std::string& word) {
        const auto extended = [&](Chord chord, const std::string& from) -> std::optional<std::string> {
            if (!press(chord)) return {};
            const auto copied = copy(copyBudget, true);
            if (copied.status != ClipboardStatus::Ok || !copied.text || !copied.text->ends_with(from)) return {};
            return copied.text;
        };
        for (int part = 0; part < wordParts && !leavesLine(word); ++part) {
            const auto peek = extended(Chord::SelectLeft, word);
            if (!peek) return "error.platform.timeout";
            if (*peek == word) return {};
            const auto lead = utf8ToWide(std::string_view(*peek).substr(0, peek->size() - word.size()));
            if (!lead) return "error.platform.timeout";
            if (isBreak(lead->back()) && !blank(utf8ToWide(word).value_or(L""))) {
                return press(Chord::SelectRight) ? "" : "error.platform.input";
            }
            const auto next = extended(Chord::LastWord, *peek);
            if (!next) return "error.platform.timeout";
            word = *next;
        }
        return "error.platform.no_selection";
    }

    ReplaceOutcome convert() {
        std::optional<std::string> replacement;
        if (undo_) replacement = undo_->before;
        else replacement = transformed();
        if (!replacement) return finish(error("error.platform.transform"));
        const auto wide = utf8ToWide(*replacement);
        if (!wide || wide->find(L'\0') != std::wstring::npos) return finish(error("error.platform.transform"));
        if (wide->size() > textLimit) return finish(error("error.platform.too_large"));
        if ((*replacement == source_ && !undo_ && !options_.insert) || (options_.insert && wide->empty())) {
            ReplaceOutcome result;
            result.ok = true;
            result.text = std::move(*replacement);
            return finish(std::move(result));
        }
        deadline_ = Clock::now() + options_.budget;
        if (const auto key = verify(); !key.empty()) {
            return finish(key == "error.platform.password" ? error(key) : error(key, *replacement));
        }
        originalLayout_ = GetKeyboardLayout(target_.thread);
        replacementWide_ = *wide;
        if (wide->empty()) {
            dispatched_ = press(Chord::Delete);
            if (!dispatched_) return finish(error("error.platform.input", *replacement));
        } else if (const auto key = paste(*wide); !key.empty()) {
            return finish(error(key, *replacement));
        }
        ReplaceOutcome result;
        result.ok = true;
        result.undone = undo_.has_value();
        result.text = std::move(*replacement);
        return finish(std::move(result));
    }

    std::string_view verify() {
        if (!io_.focused(target_)) return "error.platform.focus";
        if (copyPending_) adoptLateCopy();
        if (stepsToSelect_) {
            if (!press(Chord::SelectLeft, stepsToSelect_)) return "error.platform.input";
            selectedLeft_ = true;
        }
        before_ = options_.insert ? inspectSelection(target_, within(inspectBudget)) :
            inspectExpecting(target_, io_, source_, within(inspectBudget));
        if (before_.password) return "error.platform.password";
        if (!io_.focused(target_) || !sameElement(selection_, before_)) return "error.platform.focus";
        if (!options_.insert) {
            if (before_.knownSelection ? !sameText(before_.text, source_) : stepsToSelect_ != 0) {
                return undo_ ? "error.platform.undo" : "error.platform.focus";
            }
            if (before_.objects) return "error.platform.objects";
        }
        if (!before_.editable) return "error.platform.read_only";
        if (GetClipboardSequenceNumber() != clipboard_->expected()) return "error.platform.clipboard_changed";
        return Clock::now() >= deadline_ ? "error.platform.timeout" : "";
    }

    std::string_view paste(std::wstring_view text) {
        ClipboardStatus published;
        const auto publishDeadline = within(copyBudget);
        do {
            if (!io_.focused(target_)) return "error.platform.focus";
            published = window_.publish(text, clipboard_->expected());
            if (published != ClipboardStatus::Busy) break;
            Sleep(5);
        } while (Clock::now() < publishDeadline);
        if (window_.sequence()) clipboard_->written = window_.sequence();
        if (published != ClipboardStatus::Ok) {
            return published == ClipboardStatus::Changed ? "error.platform.clipboard_changed" :
                "error.platform.clipboard_write";
        }
        if (GetClipboardOwner() != window_.window() || GetClipboardSequenceNumber() != window_.sequence()) {
            return "error.platform.clipboard_changed";
        }
        window_.expectPaste();
        bool interrupted = false;
        try {
            dispatched_ = io_.paste(target_, window_.window(), options_.inputTag, deadline_);
        } catch (...) {
            dispatched_ = interrupted = true;
        }
        if (!dispatched_) return "error.platform.input";
        window_.yield();
        lock_.reset();
        switch (pasteProof()) {
        case PasteProof::Read: return interrupted ? "error.platform.unexpected" : "";
        case PasteProof::Replaced: return "error.platform.clipboard_changed";
        case PasteProof::Unproven:
            clipboard_->leave();
            return "error.platform.paste_pending";
        default:
            if (interrupted) return "error.platform.unexpected";
            return io_.focused(target_) ? "error.platform.paste_timeout" : "error.platform.focus";
        }
    }

    PasteProof pasteProof() {
        try {
            return awaitPaste(target_, window_, before_, options_.patience);
        } catch (...) {
            return awaitPaste(target_, window_, {}, options_.patience);
        }
    }

    void collapse(ReplaceOutcome& result) {
        if (!std::exchange(selectedLeft_, false) || dispatched_) return;
        const auto leftover = stepsToSelect_ ?
            inspectExpecting(target_, io_, source_, Clock::now() + inspectBudget) :
            inspectSelection(target_, Clock::now() + inspectBudget);
        if ((leftover.knownSelection && leftover.text.empty()) || !io_.focused(target_)) return;
        if (!press(Chord::Collapse) && result.errorKey.empty()) result.errorKey = "error.platform.input";
    }

    ReplaceOutcome finish(ReplaceOutcome result) {
        collapse(result);
        if (!clipboard_) return result;
        if (copyPending_) adoptLateCopy();
        const bool partial = clipboard_->partial();
        const auto restored = clipboard_->restore();
        if (restored != ClipboardStatus::Ok && restored != ClipboardStatus::Changed) {
            result.errorKey = "error.platform.clipboard_restore";
        } else if (restored == ClipboardStatus::Ok && partial && result.errorKey.empty()) {
            result.errorKey = "error.platform.clipboard_partial";
        }
        if (std::exchange(copyPending_, false) && restored == ClipboardStatus::Ok) {
            const auto expected = clipboard_->expected();
            result.cleanup = guardLateCopy(clipboard_->release(), target_, expected, std::move(handover_),
                options_.patience, io_.userInput);
            clipboard_.reset();
        }
        return result;
    }

    void applyLayout(ReplaceOutcome& result) noexcept try {
        if (!io_.focused(target_)) return;
        if (undo_) {
            requestLayout(target_, undo_->layout);
            return;
        }
        const auto layout = layoutForText(replacementWide_, originalLayout_);
        if (layout != originalLayout_) requestLayout(target_, layout);
        if (replacementWide_.empty()) return;
        const auto anchorDeadline = Clock::now() + inspectBudget;
        Selection anchor;
        bool matches = false;
        do {
            anchor = inspectSelection(target_, anchorDeadline, caretUnits(target_, replacementWide_));
            matches = anchorMatches(target_, anchor, result.text) && sameElement(selection_, anchor);
            if (!matches) shortPause();
        } while (!matches && anchor.knownSelection && Clock::now() < anchorDeadline);
        if (matches) {
            result.undoLease = recordLayoutUndo(target_, {source_, result.text, anchor.element, anchor.caret,
                stepsLeft(replacementWide_), originalLayout_});
        }
    } catch (...) {
        result.undoLease = {};
    }

    const FocusTarget target_;
    const TextTransform& transform_;
    const ReplaceOptions& options_;
    const ReplaceIo& io_;
    std::optional<SessionLock> lock_{std::in_place};
    PasteClipboard window_;
    Handover handover_;
    std::optional<ClipboardTransaction> clipboard_;
    Deadline deadline_ = Clock::now() + options_.budget;
    Selection selection_, before_;
    std::optional<LayoutUndo> undo_;
    std::string source_;
    std::wstring replacementWide_;
    HKL originalLayout_ = nullptr;
    unsigned stepsToSelect_ = 0;
    bool selectedLeft_ = false;
    bool dispatched_ = false;
    bool copyPending_ = false;
    bool copiedObjects_ = false;
};

}

ReplaceOutcome replace(FocusTarget target, const TextTransform& transform, const ReplaceOptions& options,
    const ReplaceIo& io) {
    try {
        return Replacement(target, transform, options, io).run();
    } catch (...) {
        return error("error.platform.unexpected");
    }
}

}
namespace platform {

bool waitForReplacement(DWORD milliseconds) {
    const WinHandle mutex(replacementMutex());
    if (!mutex) return true;
    const auto state = WaitForSingleObject(mutex.get(), milliseconds);
    if (state != WAIT_OBJECT_0 && state != WAIT_ABANDONED) return false;
    ReleaseMutex(mutex.get());
    return true;
}

}

}
