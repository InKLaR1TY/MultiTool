#include "shellmenu.h"
#include "shared/strings.h"

#include <cstring>
#include <thread>

namespace mt {

bool openClipboardWithRetry(HWND owner, const ClipboardOpener& open) {
    using namespace std::chrono_literals;
    constexpr int minimumAttempts = 8;
    const auto deadline = std::chrono::steady_clock::now() + 200ms;
    for (int attempt = 1; !open(owner); ++attempt) {
        if (attempt >= minimumAttempts && std::chrono::steady_clock::now() >= deadline) return false;
        std::this_thread::sleep_for(10ms);
    }
    return true;
}

bool copyTextToClipboard(std::string_view text) {
    const auto wide = utf8ToWide(text);
    if (!wide) return false;
    const auto size = (wide->size() + 1) * sizeof(wchar_t);
    HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, size);
    if (!memory) return false;
    auto* buffer = GlobalLock(memory);
    if (buffer) {
        std::memcpy(buffer, wide->c_str(), size);
        GlobalUnlock(memory);
    }
    const auto owner = CreateWindowExW(0, L"STATIC", nullptr, 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, nullptr, nullptr);
    bool copied = false;
    if (buffer && owner && openClipboardWithRetry(owner, OpenClipboard)) {
        copied = EmptyClipboard() && SetClipboardData(CF_UNICODETEXT, memory) != nullptr;
        CloseClipboard();
    }
    if (owner) DestroyWindow(owner);
    if (!copied) GlobalFree(memory);
    return copied;
}

}
