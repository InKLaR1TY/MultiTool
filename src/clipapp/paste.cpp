#include "paste.h"

#include "palette/window.h"
#include "platform/platform_internal.h"
#include "screenapp/surface.h"

namespace mt::clipapp {
namespace {

constexpr ULONG_PTR inputTag = 0x4D54504C;

}

bool Paster::focus() const {
    if (!IsWindow(target_)) return false;
    if (GetForegroundWindow() != target_) palette::forceForeground(target_);
    for (int i = 0; i < 25 && GetForegroundWindow() != target_; ++i) screenapp::pumpFor(20);
    return GetForegroundWindow() == target_;
}

bool Paster::press(DWORD sequence) const {
    for (int i = 0; i < 75; ++i) {
        const auto held = platform::pressedModifiers();
        if (std::ranges::none_of(held, [](bool value) { return value; })) break;
        screenapp::pumpFor(20);
    }
    return GetForegroundWindow() == target_ && GetClipboardSequenceNumber() == sequence && platform::injectChord(platform::Chord::Paste, 1, inputTag);
}

std::optional<clip::Content> joined(const std::vector<clip::Content>& contents) {
    clip::Content result;
    for (const auto& content : contents) {
        if (content.text.empty() || !content.files.empty()) return std::nullopt;
        result.text += (result.text.empty() ? "" : "\r\n") + content.text;
    }
    return contents.empty() ? std::nullopt : std::optional(result);
}

Pasted Paster::paste(HWND owner, const std::vector<clip::Content>& contents, bool plain) const {
    if (contents.empty()) return Pasted::Failed;
    std::vector<clip::Content> parts = contents;
    if (parts.size() > 1) if (auto whole = joined(parts)) parts = {std::move(*whole)};
    DWORD process = 0;
    GetWindowThreadProcessId(target_, &process);
    const bool allowed = process && platform::canAccess(process);
    for (std::size_t i = 0; i < parts.size(); ++i) {
        if (i) screenapp::pumpFor(450);
        if (!clip::put(owner, parts[i], plain, contents.size() > 1)) {
            screenapp::notify("clip.error.clipboard", {}, true);
            return i ? Pasted::Copied : Pasted::Failed;
        }
        const DWORD sequence = GetClipboardSequenceNumber();
        if (!allowed || !focus() || !press(sequence)) {
            screenapp::notify("clip.pasted_manually");
            return Pasted::Copied;
        }
    }
    return Pasted::Done;
}

}
