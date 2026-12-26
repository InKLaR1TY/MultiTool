#pragma once

#include "shared/actions.h"
#include "shared/win_handle.h"

#include <chrono>
#include <memory>
#include <thread>

namespace mt {

struct FocusTarget {
    HWND window = nullptr;
    HWND focus = nullptr;
    DWORD thread = 0;
    DWORD process = 0;
    bool operator==(const FocusTarget&) const = default;
    explicit operator bool() const { return window && focus && thread && process; }
};

FocusTarget captureFocusTarget(HWND window);
ActionContext readContext(HWND window, POINT cursor, std::chrono::milliseconds budget, std::string* errorKey = nullptr);
bool isExcludedProcess(std::wstring_view name, const Json& additional);

enum class ClipboardStatus { Ok, Busy, Unsupported, Changed, Failed };

class ClipboardSnapshot {
public:
    explicit ClipboardSnapshot(HWND owner);
    ~ClipboardSnapshot();
    ClipboardSnapshot(ClipboardSnapshot&&) noexcept;
    ClipboardSnapshot& operator=(ClipboardSnapshot&&) noexcept;

    ClipboardStatus status() const;
    DWORD sequence() const;
    bool hasUnsupportedFormats() const;
    ClipboardStatus restoreIfOwned(HWND owner, DWORD ownedSequence);

private:
    struct Data;
    std::unique_ptr<Data> data_;
};

struct ReplaceOptions {
    FocusTarget expectedFocus;
    std::chrono::milliseconds budget{2000};
    std::chrono::milliseconds patience{15000};
    bool layoutFix = false;
    bool insert = false;
    Json excludedProcesses;
    ULONG_PTR inputTag = 0x4D54504C;
};

struct ReplaceOutcome {
    bool ok = false;
    bool undone = false;
    std::string text;
    std::string errorKey;
    WinHandle undoLease;
    std::jthread cleanup;
};

using TextTransform = std::function<std::optional<std::string>(std::string)>;
ReplaceOutcome replaceSelection(HWND window, const TextTransform& transform, ReplaceOptions options = {});
void waitForLayoutUndo(const ReplaceOutcome& outcome);
void waitForCleanup(ReplaceOutcome& outcome);

}
