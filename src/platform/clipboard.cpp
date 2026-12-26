#include "platform_internal.h"
#include "shared/strings.h"

#include <algorithm>
#include <cstring>

namespace mt {
namespace {

class OpenClipboardScope {
public:
    explicit OpenClipboardScope(HWND owner) : open_(OpenClipboard(owner) != FALSE) {}
    ~OpenClipboardScope() { if (open_) CloseClipboard(); }
    explicit operator bool() const { return open_; }

private:
    bool open_;
};

struct GlobalFreeMemory {
    void operator()(void* memory) const { GlobalFree(memory); }
};

using GlobalMemory = std::unique_ptr<void, GlobalFreeMemory>;

GlobalMemory clipboardBytes(const void* source, SIZE_T size) {
    GlobalMemory memory(GlobalAlloc(GMEM_MOVEABLE, size));
    if (!memory) return {};
    const auto destination = GlobalLock(memory.get());
    if (!destination) return {};
    std::memcpy(destination, source, size);
    GlobalUnlock(memory.get());
    return memory;
}

bool commitFormat(UINT format, GlobalMemory& memory) {
    if (!SetClipboardData(format, memory.get())) return false;
    memory.release();
    return true;
}

struct RegisteredFormats {
    UINT html = RegisterClipboardFormatW(L"HTML Format");
    UINT rtf = RegisterClipboardFormatW(L"Rich Text Format");
    UINT png = RegisterClipboardFormatW(L"PNG");
    UINT chromiumData = RegisterClipboardFormatW(L"Chromium Web Custom MIME Data Format");
    std::array<UINT, 9> metadata{
        RegisterClipboardFormatW(L"Preferred DropEffect"),
        RegisterClipboardFormatW(L"Shell IDList Array"),
        RegisterClipboardFormatW(L"FileName"),
        RegisterClipboardFormatW(L"FileNameW"),
        RegisterClipboardFormatW(L"ZoneIdentifier"),
        RegisterClipboardFormatW(L"DataObjectAttributes"),
        RegisterClipboardFormatW(L"DataObjectAttributesRequiringElevation"),
        RegisterClipboardFormatW(L"Chromium internal source URL"),
        RegisterClipboardFormatW(L"Chromium internal source RFH token")
    };
    std::array<UINT, 3> virtualFiles{
        RegisterClipboardFormatW(L"FileGroupDescriptorW"),
        RegisterClipboardFormatW(L"FileGroupDescriptor"),
        RegisterClipboardFormatW(L"FileContents")
    };
    std::array<UINT, 2> oleBookkeeping{
        RegisterClipboardFormatW(L"DataObject"),
        RegisterClipboardFormatW(L"Ole Private Data")
    };
    std::array<UINT, 4> oleObjects{
        RegisterClipboardFormatW(L"Embed Source"),
        RegisterClipboardFormatW(L"Embedded Object"),
        RegisterClipboardFormatW(L"Link Source"),
        RegisterClipboardFormatW(L"Native")
    };
    std::array<UINT, 2> lineCopy{
        RegisterClipboardFormatW(L"MSDEVLineSelect"),
        RegisterClipboardFormatW(L"VisualStudioEditorOperationsLineCutCopyClipboardTag")
    };
    std::array<UINT, 3> privacy{
        RegisterClipboardFormatW(L"ExcludeClipboardContentFromMonitorProcessing"),
        RegisterClipboardFormatW(L"CanIncludeInClipboardHistory"),
        RegisterClipboardFormatW(L"CanUploadToCloudClipboard")
    };
};

const RegisteredFormats& formats() {
    static const RegisteredFormats ids;
    return ids;
}

template<std::size_t Count>
bool listed(const std::array<UINT, Count>& list, UINT format) {
    return std::ranges::find(list, format) != list.end();
}

enum class FormatKind { Content, Metadata, Extra, VirtualFile, Skipped, Lost };

FormatKind formatKind(UINT format) {
    const auto& ids = formats();
    switch (format) {
    case CF_UNICODETEXT:
    case CF_TEXT:
    case CF_OEMTEXT:
    case CF_DIB:
    case CF_DIBV5:
    case CF_HDROP:
        return FormatKind::Content;
    case CF_LOCALE:
        return FormatKind::Metadata;
    case CF_BITMAP:
    case CF_PALETTE:
        return IsClipboardFormatAvailable(CF_DIB) || IsClipboardFormatAvailable(CF_DIBV5) ?
            FormatKind::Skipped : FormatKind::Lost;
    default:
        break;
    }
    if (format == ids.html || format == ids.rtf || format == ids.png) return FormatKind::Content;
    if (format == ids.chromiumData || listed(ids.metadata, format) || listed(ids.privacy, format)) {
        return FormatKind::Metadata;
    }
    if (listed(ids.virtualFiles, format)) return FormatKind::VirtualFile;
    if (listed(ids.oleBookkeeping, format)) return FormatKind::Skipped;
    if (format < 0xC000 || listed(ids.oleObjects, format)) return FormatKind::Lost;
    return FormatKind::Extra;
}

std::string_view lockedText(HANDLE handle) {
    const auto data = static_cast<const char*>(GlobalLock(handle));
    return data ? std::string_view(data, GlobalSize(handle)) : std::string_view{};
}

bool copiedObjects() {
    for (const auto format : {formats().html, formats().rtf}) {
        if (!IsClipboardFormatAvailable(format)) continue;
        const auto handle = GetClipboardData(format);
        const auto text = lockedText(handle);
        if (text.empty()) continue;
        const bool found = format == formats().html ? platform::htmlHasObjects(text) : platform::rtfHasObjects(text);
        GlobalUnlock(handle);
        return found;
    }
    return false;
}

bool copiedWholeLine() {
    if (std::ranges::any_of(formats().lineCopy, [](UINT format) { return IsClipboardFormatAvailable(format) != FALSE; })) {
        return true;
    }
    if (!IsClipboardFormatAvailable(formats().chromiumData)) return false;
    const auto handle = GetClipboardData(formats().chromiumData);
    const auto data = static_cast<const wchar_t*>(GlobalLock(handle));
    if (!data) return false;
    const bool marked = std::wstring_view(data, GlobalSize(handle) / sizeof(wchar_t))
        .find(L"\"isFromEmptySelection\":true") != std::wstring_view::npos;
    GlobalUnlock(handle);
    return marked;
}

constexpr SIZE_T snapshotLimit = 128 * 1024 * 1024;
constexpr ULONGLONG extraFormatsTime = 200;

}

struct ClipboardSnapshot::Data {
    ClipboardStatus status = ClipboardStatus::Busy;
    DWORD sequence = 0;
    bool lost = false;
    std::vector<std::pair<UINT, GlobalMemory>> items;
};

ClipboardSnapshot::ClipboardSnapshot(HWND owner) : data_(std::make_unique<Data>()) {
    const OpenClipboardScope clipboard(owner);
    if (!clipboard) return;
    const bool realFiles = IsClipboardFormatAvailable(CF_HDROP) != FALSE;
    const auto started = GetTickCount64();
    SIZE_T total = 0;
    bool content = false, foreign = false, virtualFiles = false;
    UINT format = 0;
    for (;;) {
        SetLastError(ERROR_SUCCESS);
        format = EnumClipboardFormats(format);
        if (!format) {
            if (GetLastError() != ERROR_SUCCESS) {
                data_->status = ClipboardStatus::Failed;
                return;
            }
            break;
        }
        const auto kind = formatKind(format);
        if (kind == FormatKind::Skipped) continue;
        if (kind == FormatKind::VirtualFile) {
            virtualFiles |= !realFiles;
            continue;
        }
        const bool extra = kind == FormatKind::Extra;
        foreign |= extra || kind == FormatKind::Lost;
        if (kind == FormatKind::Lost || (extra && GetTickCount64() - started > extraFormatsTime)) {
            data_->lost = true;
            continue;
        }
        const auto source = GetClipboardData(format);
        const SIZE_T size = GlobalSize(source);
        const auto bytes = size ? GlobalLock(source) : nullptr;
        if (!bytes) {
            data_->lost = true;
            continue;
        }
        const bool fits = size <= snapshotLimit - total;
        auto copy = fits ? clipboardBytes(bytes, size) : GlobalMemory{};
        GlobalUnlock(source);
        if (!copy) {
            data_->lost = true;
            if (extra) continue;
            data_->status = ClipboardStatus::Failed;
            return;
        }
        total += size;
        content |= kind == FormatKind::Content;
        data_->items.emplace_back(format, std::move(copy));
    }
    data_->sequence = GetClipboardSequenceNumber();
    data_->status = virtualFiles || ((foreign || data_->lost) && !content) ? ClipboardStatus::Unsupported :
        ClipboardStatus::Ok;
}

ClipboardSnapshot::~ClipboardSnapshot() = default;
ClipboardSnapshot::ClipboardSnapshot(ClipboardSnapshot&&) noexcept = default;
ClipboardSnapshot& ClipboardSnapshot::operator=(ClipboardSnapshot&&) noexcept = default;
ClipboardStatus ClipboardSnapshot::status() const { return data_->status; }
DWORD ClipboardSnapshot::sequence() const { return data_->sequence; }
bool ClipboardSnapshot::hasUnsupportedFormats() const { return data_->lost; }

ClipboardStatus ClipboardSnapshot::restoreIfOwned(HWND owner, DWORD ownedSequence) {
    if (data_->status != ClipboardStatus::Ok) return data_->status;
    if (!IsWindow(owner)) return ClipboardStatus::Failed;
    std::vector<std::pair<UINT, GlobalMemory>> copies;
    const auto keep = [&](UINT format, const void* bytes, SIZE_T size) {
        copies.emplace_back(format, clipboardBytes(bytes, size));
        return copies.back().second != nullptr;
    };
    for (const auto& [format, memory] : data_->items) {
        const auto bytes = GlobalLock(memory.get());
        const bool kept = bytes && keep(format, bytes, GlobalSize(memory.get()));
        if (bytes) GlobalUnlock(memory.get());
        if (!kept) return ClipboardStatus::Failed;
    }
    constexpr DWORD zero = 0;
    for (const auto mark : {formats().privacy[1], formats().privacy[2]}) {
        const bool present = std::ranges::any_of(copies, [=](const auto& item) { return item.first == mark; });
        if (!copies.empty() && !present && !keep(mark, &zero, sizeof(zero))) return ClipboardStatus::Failed;
    }
    bool restored = true;
    {
        const OpenClipboardScope clipboard(owner);
        if (!clipboard) return ClipboardStatus::Busy;
        if (GetClipboardSequenceNumber() != ownedSequence && GetClipboardOwner() != owner) return ClipboardStatus::Changed;
        if (!EmptyClipboard()) return ClipboardStatus::Failed;
        for (auto& [format, memory] : copies) restored &= commitFormat(format, memory);
        data_->sequence = GetClipboardSequenceNumber();
    }
    const auto current = GetClipboardSequenceNumber();
    if (GetClipboardOwner() == owner) data_->sequence = current;
    return restored ? ClipboardStatus::Ok : ClipboardStatus::Failed;
}

namespace platform {

bool htmlHasObjects(std::string_view html) {
    if (const auto end = html.find('\0'); end != html.npos) html = html.substr(0, end);
    constexpr std::string_view startMark = "<!--StartFragment", endMark = "<!--EndFragment";
    if (const auto start = html.find(startMark); start != html.npos) html.remove_prefix(start + startMark.size());
    if (const auto end = html.rfind(endMark); end != html.npos) html = html.substr(0, end);
    constexpr std::array<std::string_view, 10> tags{"img", "table", "tr", "td", "svg", "object", "embed", "video",
        "canvas", "math"};
    for (auto at = html.find('<'); at != html.npos; at = html.find('<', at + 1)) {
        std::string name;
        for (auto index = at + 1; index < html.size() && name.size() < 8; ++index) {
            const auto letter = static_cast<char>(html[index] | 0x20);
            if (letter < 'a' || letter > 'z') break;
            name.push_back(letter);
        }
        if (std::ranges::find(tags, name) != tags.end()) return true;
    }
    return false;
}

bool rtfHasObjects(std::string_view rtf) {
    constexpr std::array<std::string_view, 3> words{"\\pict", "\\object", "\\trowd"};
    return std::ranges::any_of(words, [=](std::string_view word) {
        for (auto at = rtf.find(word); at != rtf.npos; at = rtf.find(word, at + 1)) {
            const auto next = at + word.size() < rtf.size() ? rtf[at + word.size()] : ' ';
            if (next < 'a' || next > 'z') return true;
        }
        return false;
    });
}

ClipboardText readCopiedText(DWORD previous, DWORD process) {
    const OpenClipboardScope clipboard(nullptr);
    if (!clipboard) return {};
    const auto sequence = GetClipboardSequenceNumber();
    if (sequence == previous) return {};
    DWORD ownerProcess = 0;
    const auto owner = GetClipboardOwner();
    GetWindowThreadProcessId(owner, &ownerProcess);
    if (owner && ownerProcess != process) return {ClipboardStatus::Changed, sequence, {}};

    const auto handle = GetClipboardData(CF_UNICODETEXT);
    const auto size = GlobalSize(handle) / sizeof(wchar_t);
    const auto data = static_cast<const wchar_t*>(GlobalLock(handle));
    ClipboardText result{ClipboardStatus::Ok};
    if (data) {
        const auto limit = (std::min)(size, static_cast<SIZE_T>(textLimit) + 1);
        const auto end = std::find(data, data + limit, L'\0');
        if (end != data + limit) result.text = wideToUtf8(std::wstring_view(data, end));
        result.tooLarge = limit > textLimit && end == data + limit;
        GlobalUnlock(handle);
    }
    result.wholeLine = copiedWholeLine();
    result.objects = result.text && !result.text->empty() && copiedObjects();
    result.sequence = GetClipboardSequenceNumber();
    return result;
}

DWORD clipboardOwnerProcess() {
    DWORD process = 0;
    GetWindowThreadProcessId(GetClipboardOwner(), &process);
    return process;
}

PasteClipboard::PasteClipboard(DWORD targetProcess) : targetProcess_(targetProcess) {
    const auto instance = GetModuleHandleW(nullptr);
    WNDCLASSW type{};
    type.lpfnWndProc = procedure;
    type.hInstance = instance;
    type.lpszClassName = clipboardClass;
    if (!RegisterClassW(&type) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return;
    window_ = CreateWindowExW(0, type.lpszClassName, nullptr, 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, instance, this);
}

PasteClipboard::~PasteClipboard() {
    if (window_) DestroyWindow(window_);
    if (text_) GlobalFree(text_);
}

ClipboardStatus PasteClipboard::publish(std::wstring_view text, DWORD expected) {
    if (!window_) return ClipboardStatus::Failed;
    if (value_ != text) value_ = text;
    GlobalMemory copy = clipboardBytes(value_.c_str(), (value_.size() + 1) * sizeof(wchar_t));
    if (!copy) return ClipboardStatus::Failed;

    constexpr DWORD zero = 0;
    std::array<GlobalMemory, 3> marks;
    for (std::size_t index = 0; index < marks.size(); ++index) {
        marks[index] = clipboardBytes(&zero, sizeof(zero));
        if (!marks[index] || !formats().privacy[index]) return ClipboardStatus::Failed;
    }

    bool marked = true;
    {
        const OpenClipboardScope clipboard(window_);
        if (!clipboard) return ClipboardStatus::Busy;
        if (GetClipboardSequenceNumber() != expected) return ClipboardStatus::Changed;
        if (!EmptyClipboard()) return ClipboardStatus::Failed;
        for (std::size_t index = 0; index < marks.size(); ++index) {
            marked &= commitFormat(formats().privacy[index], marks[index]);
        }
        if (marked) {
            if (text_) GlobalFree(text_);
            text_ = copy.release();
            SetClipboardData(CF_UNICODETEXT, nullptr);
            marked = IsClipboardFormatAvailable(CF_UNICODETEXT) != FALSE;
        }
        sequence_ = GetClipboardSequenceNumber();
    }
    if (GetClipboardOwner() == window_) {
        const auto current = GetClipboardSequenceNumber();
        if (GetClipboardOwner() == window_) sequence_ = current;
    }
    return marked ? ClipboardStatus::Ok : ClipboardStatus::Failed;
}

ClipboardStatus PasteClipboard::refreshSequence() {
    if (republish_) return ClipboardStatus::Busy;
    if (lost_) return ClipboardStatus::Changed;
    const auto current = GetClipboardSequenceNumber();
    if (GetClipboardOwner() != window_) return ClipboardStatus::Changed;
    sequence_ = current;
    return ClipboardStatus::Ok;
}

void PasteClipboard::expectPaste() {
    if (reader_ != PasteReader::None) reader_ = PasteReader::Other;
}

void PasteClipboard::forget() {
    if (text_) GlobalFree(std::exchange(text_, nullptr));
    value_.clear();
}

bool PasteClipboard::paused() {
    std::erase_if(pausers_, [](const auto& pauser) {
        return WaitForSingleObject(pauser.second.get(), 0) == WAIT_OBJECT_0;
    });
    return !pausers_.empty() || republish_;
}

void PasteClipboard::pump(std::chrono::milliseconds wait) {
    MsgWaitForMultipleObjectsEx(0, nullptr, static_cast<DWORD>(wait.count()), QS_ALLINPUT, 0);
    MSG message{};
    while (PeekMessageW(&message, window_, 0, 0, PM_REMOVE)) DispatchMessageW(&message);
    if (republish_) republish();
}

void PasteClipboard::republish() {
    const auto status = publish(std::wstring(value_), republish_);
    if (status == ClipboardStatus::Busy) return;
    lost_ = status != ClipboardStatus::Ok;
    republish_ = 0;
}

LRESULT PasteClipboard::pause(DWORD targetProcess, HWND pauser) {
    if (std::ranges::any_of(pausers_, [=](const auto& entry) { return entry.first == pauser; })) return pauseAccepted;
    if (!yielding_ || targetProcess == targetProcess_) return pauseLater;
    DWORD owner = 0;
    GetWindowThreadProcessId(pauser, &owner);
    WinHandle process(OpenProcess(SYNCHRONIZE, FALSE, owner));
    if (!process) return pauseLater;
    if (pausers_.empty() && !republish_) held_ = !value_.empty() && GetClipboardOwner() == window_;
    pausers_.emplace_back(pauser, std::move(process));
    return pauseAccepted;
}

void PasteClipboard::resume(HWND pauser, DWORD sequence) {
    const auto found = std::ranges::find(pausers_, pauser, [](const auto& entry) { return entry.first; });
    if (found == pausers_.end()) return;
    pausers_.erase(found);
    if (!pausers_.empty()) return;
    resumed_ = sequence;
    if (!held_ || GetClipboardOwner() == window_) return;
    if (sequence && sequence == GetClipboardSequenceNumber()) {
        republish_ = sequence;
        republish();
    } else {
        lost_ = true;
    }
}

void PasteClipboard::render(bool all) {
    if (!text_ || GetClipboardOwner() != window_ || !SetClipboardData(CF_UNICODETEXT, text_)) return;
    text_ = nullptr;
    sequence_ = GetClipboardSequenceNumber();
    if (all || !pausers_.empty() || reader_ == PasteReader::Target) return;
    DWORD process = 0;
    GetWindowThreadProcessId(GetOpenClipboardWindow(), &process);
    reader_ = process == targetProcess_ ? PasteReader::Target : PasteReader::Other;
}

LRESULT CALLBACK PasteClipboard::procedure(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    if (message == WM_NCCREATE) {
        const auto create = reinterpret_cast<const CREATESTRUCTW*>(lParam);
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(create->lpCreateParams));
    }
    const auto self = reinterpret_cast<PasteClipboard*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (!self) return DefWindowProcW(window, message, wParam, lParam);
    switch (message) {
    case WM_RENDERFORMAT:
        if (wParam == CF_UNICODETEXT) self->render(false);
        return 0;
    case WM_RENDERALLFORMATS: {
        const OpenClipboardScope clipboard(window);
        if (clipboard) self->render(true);
        return 0;
    }
    case pauseMessage:
        return self->pause(static_cast<DWORD>(wParam), reinterpret_cast<HWND>(lParam));
    case resumeMessage:
        self->resume(reinterpret_cast<HWND>(wParam), static_cast<DWORD>(lParam));
        return 1;
    default:
        return DefWindowProcW(window, message, wParam, lParam);
    }
}

}
}
