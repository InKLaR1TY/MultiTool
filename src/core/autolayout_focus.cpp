#include "autolayout_focus.h"

#include "strings.h"
#include "win_handle.h"

#include <ole2.h>
#include <uiautomation.h>
#include <wrl/client.h>
#include <wrl/implements.h>

#include <algorithm>
#include <utility>

namespace mt::core {
namespace {

using Microsoft::WRL::ComPtr;

bool classIs(HWND window, const wchar_t* expected) {
    wchar_t name[128]{};
    return GetClassNameW(window, name, static_cast<int>(std::size(name))) && equalsIgnoreCase(name, expected);
}

bool regularProcess(HANDLE process) {
    HANDLE raw = nullptr;
    if (!OpenProcessToken(process, TOKEN_QUERY, &raw)) return false;
    const WinHandle token(raw);
    TOKEN_ELEVATION elevated{};
    DWORD size = 0;
    if (!GetTokenInformation(token.get(), TokenElevation, &elevated, sizeof(elevated), &size) ||
        elevated.TokenIsElevated) return false;
    alignas(TOKEN_MANDATORY_LABEL) BYTE integrity[256]{};
    if (!GetTokenInformation(token.get(), TokenIntegrityLevel, integrity, sizeof(integrity), &size)) return false;
    const auto sid = reinterpret_cast<const TOKEN_MANDATORY_LABEL*>(integrity)->Label.Sid;
    return IsValidSid(sid) && *GetSidSubAuthorityCount(sid) &&
        *GetSidSubAuthority(sid, *GetSidSubAuthorityCount(sid) - 1) <= SECURITY_MANDATORY_MEDIUM_PLUS_RID;
}

ComPtr<IUIAutomation> automation() {
    ComPtr<IUIAutomation> client;
    ComPtr<IUIAutomation2> timed;
    if (FAILED(CoCreateInstance(__uuidof(CUIAutomation8), nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&client))) ||
        FAILED(client.As(&timed)) || FAILED(timed->put_ConnectionTimeout(150)) ||
        FAILED(timed->put_TransactionTimeout(200))) return {};
    return client;
}

class FocusEvents : public Microsoft::WRL::RuntimeClass<Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>,
    IUIAutomationFocusChangedEventHandler> {
public:
    explicit FocusEvents(std::weak_ptr<TypingProbe> probe) : probe_(std::move(probe)) {}

    HRESULT STDMETHODCALLTYPE HandleFocusChangedEvent(IUIAutomationElement*) override {
        if (const auto probe = probe_.lock()) probe->focusChanged();
        return S_OK;
    }

private:
    std::weak_ptr<TypingProbe> probe_;
};

bool emptyField(IUIAutomationElement& element) {
    ComPtr<IUIAutomationTextPattern> text;
    BSTR value = nullptr;
    HRESULT read = E_FAIL;
    if (SUCCEEDED(element.GetCurrentPatternAs(UIA_TextPatternId, IID_PPV_ARGS(&text))) && text) {
        ComPtr<IUIAutomationTextRange> range;
        if (SUCCEEDED(text->get_DocumentRange(&range)) && range) read = range->GetText(4, &value);
    } else {
        ComPtr<IUIAutomationValuePattern> field;
        if (SUCCEEDED(element.GetCurrentPatternAs(UIA_ValuePatternId, IID_PPV_ARGS(&field))) && field) read = field->get_CurrentValue(&value);
    }
    const std::wstring_view content(value ? value : L"", value ? SysStringLen(value) : 0);
    const bool empty = SUCCEEDED(read) && content.size() < 4 && content.find_first_not_of(L"\r\n") == content.npos;
    SysFreeString(value);
    return empty;
}

std::wstring textBefore(IUIAutomation& automation, TypingTarget target) {
    ComPtr<IUIAutomationElement> element;
    ComPtr<IUIAutomationTextPattern> pattern;
    ComPtr<IUIAutomationTextRangeArray> ranges;
    ComPtr<IUIAutomationTextRange> caret, field;
    BOOL password = TRUE;
    int process = 0, moved = 0, outside = 0;
    if (typingTarget() != target || FAILED(automation.GetFocusedElement(&element)) || !element ||
        FAILED(element->get_CurrentProcessId(&process)) || static_cast<DWORD>(process) != target.process ||
        FAILED(element->get_CurrentIsPassword(&password)) || password ||
        FAILED(element->GetCurrentPatternAs(UIA_TextPatternId, IID_PPV_ARGS(&pattern))) || !pattern ||
        FAILED(pattern->GetSelection(&ranges)) || !ranges || FAILED(ranges->GetElement(0, &caret)) || !caret ||
        FAILED(caret->MoveEndpointByRange(TextPatternRangeEndpoint_End, caret.Get(), TextPatternRangeEndpoint_Start)) ||
        FAILED(caret->MoveEndpointByUnit(TextPatternRangeEndpoint_Start, TextUnit_Character, -typingContext, &moved)) ||
        FAILED(pattern->get_DocumentRange(&field)) || !field ||
        FAILED(caret->CompareEndpoints(TextPatternRangeEndpoint_Start, field.Get(), TextPatternRangeEndpoint_Start, &outside)) ||
        (outside < 0 && FAILED(caret->MoveEndpointByRange(TextPatternRangeEndpoint_Start, field.Get(), TextPatternRangeEndpoint_Start)))) return {};
    BSTR value = nullptr;
    std::wstring result;
    if (SUCCEEDED(caret->GetText(typingContext, &value)) && value) {
        result.assign(value, SysStringLen(value));
        SecureZeroMemory(value, SysStringByteLen(value));
    }
    SysFreeString(value);
    return result;
}

TypingAccess checkPassword(IUIAutomation& automation, TypingTarget target, bool& empty) {
    if (typingTarget() != target) return TypingAccess::Unknown;
    ComPtr<IUIAutomationCacheRequest> cache;
    ComPtr<IUIAutomationElement> element;
    if (FAILED(automation.CreateCacheRequest(&cache)) || !cache) return TypingAccess::Unknown;
    for (const auto property : {UIA_ProcessIdPropertyId, UIA_HasKeyboardFocusPropertyId, UIA_IsEnabledPropertyId,
        UIA_ControlTypePropertyId, UIA_IsPasswordPropertyId, UIA_ValueIsReadOnlyPropertyId}) {
        if (FAILED(cache->AddProperty(property))) return TypingAccess::Unknown;
    }
    if (FAILED(automation.GetFocusedElementBuildCache(cache.Get(), &element)) || !element) return TypingAccess::Unknown;
    int process = 0;
    CONTROLTYPEID type = 0;
    BOOL focused = FALSE, enabled = FALSE;
    if (FAILED(element->get_CachedProcessId(&process)) || static_cast<DWORD>(process) != target.process ||
        FAILED(element->get_CachedHasKeyboardFocus(&focused)) || !focused ||
        FAILED(element->get_CachedIsEnabled(&enabled)) || !enabled ||
        FAILED(element->get_CachedControlType(&type)) ||
        (type != UIA_EditControlTypeId && type != UIA_DocumentControlTypeId)) return TypingAccess::Unknown;
    VARIANT readOnly{};
    const HRESULT editable = element->GetCachedPropertyValueEx(UIA_ValueIsReadOnlyPropertyId, TRUE, &readOnly);
    const bool blocked = SUCCEEDED(editable) && readOnly.vt == VT_BOOL && readOnly.boolVal == VARIANT_TRUE;
    VariantClear(&readOnly);
    if (blocked) return TypingAccess::Blocked;
    VARIANT password{};
    const HRESULT result = element->GetCachedPropertyValueEx(UIA_IsPasswordPropertyId, TRUE, &password);
    const auto decision = SUCCEEDED(result) && password.vt == VT_BOOL
        ? (password.boolVal == VARIANT_FALSE ? TypingAccess::Allowed : TypingAccess::Blocked) : TypingAccess::Unknown;
    VariantClear(&password);
    empty = decision == TypingAccess::Allowed && emptyField(*element.Get());
    return typingTarget() == target ? decision : TypingAccess::Unknown;
}

}

TypingTarget typingTarget() {
    TypingTarget result;
    result.front = GetForegroundWindow();
    result.thread = GetWindowThreadProcessId(result.front, nullptr);
    GUITHREADINFO gui{sizeof(gui)};
    if (!result.thread || !GetGUIThreadInfo(result.thread, &gui) || gui.hwndActive != result.front ||
        !gui.hwndFocus || gui.flags & (GUI_INMENUMODE | GUI_INMOVESIZE | GUI_POPUPMENUMODE | GUI_SYSTEMMENUMODE)) return {};
    result.focus = gui.hwndFocus;
    result.thread = GetWindowThreadProcessId(result.focus, &result.process);
    return result;
}

bool coversMonitor(HWND window) {
    RECT rect{};
    MONITORINFO monitor{sizeof(monitor)};
    if (!GetWindowRect(window, &rect) ||
        !GetMonitorInfoW(MonitorFromWindow(window, MONITOR_DEFAULTTONULL), &monitor)) return true;
    return rect.left <= monitor.rcMonitor.left && rect.top <= monitor.rcMonitor.top &&
        rect.right >= monitor.rcMonitor.right && rect.bottom >= monitor.rcMonitor.bottom;
}

bool permittedTyping(TypingTarget target, const std::vector<std::wstring>& excluded) {
    if (!target.process || target.process == GetCurrentProcessId() || coversMonitor(target.front) ||
        classIs(target.front, L"ConsoleWindowClass") || classIs(target.front, L"CASCADIA_HOSTING_WINDOW_CLASS") ||
        classIs(target.front, L"VirtualConsoleClass") || classIs(target.front, L"TscShellContainerClass")) return false;
    const WinHandle process(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, target.process));
    if (!process || !regularProcess(process.get())) return false;
    std::wstring path(32768, L'\0');
    DWORD length = static_cast<DWORD>(path.size());
    if (!QueryFullProcessImageNameW(process.get(), 0, path.data(), &length)) return false;
    const auto value = std::wstring_view(path.data(), length);
    const auto name = value.substr(value.find_last_of(L'\\') + 1);
    constexpr std::wstring_view blocked[] = {L"conhost.exe", L"openconsole.exe", L"windowsterminal.exe",
        L"cmd.exe", L"powershell.exe", L"pwsh.exe", L"mstsc.exe", L"msrdc.exe"};
    const auto matches = [name](std::wstring_view entry) { return equalsIgnoreCase(entry, name); };
    return !std::ranges::any_of(blocked, matches) && !std::ranges::any_of(excluded, matches);
}

TypingAccess classicTyping(HWND focus) {
    if (!classIs(focus, L"Edit")) return TypingAccess::Unknown;
    SetLastError(ERROR_SUCCESS);
    const auto style = GetWindowLongPtrW(focus, GWL_STYLE);
    if (!style && GetLastError() != ERROR_SUCCESS) return TypingAccess::Blocked;
    return (style & (ES_PASSWORD | ES_READONLY)) || !IsWindowEnabled(focus)
        ? TypingAccess::Blocked : TypingAccess::Allowed;
}

bool classicEmpty(HWND focus) {
    DWORD_PTR length = 0;
    return SendMessageTimeoutW(focus, WM_GETTEXTLENGTH, 0, 0, SMTO_ABORTIFHUNG | SMTO_BLOCK, 50, &length) && !length;
}

std::wstring TypingProbe::takeText() {
    const std::lock_guard lock(mutex_);
    return std::exchange(text_, {});
}

void TypingProbe::request(TypingTarget target, std::uint64_t generation, bool read) {
    {
        const std::lock_guard lock(mutex_);
        target_ = target;
        reading_ = read && (!waiting_ || reading_);
        generation_ = generation;
        waiting_ = true;
    }
    changed_.notify_one();
}

void TypingProbe::stop() {
    {
        const std::lock_guard lock(mutex_);
        stopped_ = true;
    }
    changed_.notify_one();
}

void TypingProbe::focusChanged() {
    ++focusVersion_;
    const std::lock_guard lock(mutex_);
    if (!stopped_) PostMessageW(receiver_, message_, typingFocusChanged, 0);
}

void TypingProbe::run() {
    const auto initialized = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    if (FAILED(initialized)) return;
    {
        const auto client = automation();
        const auto events = Microsoft::WRL::Make<FocusEvents>(weak_from_this());
        const bool watching = client && events && SUCCEEDED(client->AddFocusChangedEventHandler(nullptr, events.Get()));
        while (watching) {
            std::unique_lock lock(mutex_);
            changed_.wait(lock, [this] { return stopped_ || waiting_; });
            if (stopped_) break;
            const auto target = target_;
            const auto generation = generation_;
            const bool read = reading_;
            waiting_ = false;
            const auto version = focusVersion_.load();
            lock.unlock();
            if (read) {
                auto text = textBefore(*client.Get(), target);
                lock.lock();
                if (!stopped_ && version == focusVersion_ && !text.empty()) {
                    text_ = std::move(text);
                    PostMessageW(receiver_, message_, typingTextRead, static_cast<LPARAM>(generation));
                }
                continue;
            }
            bool empty = false;
            const auto decision = checkPassword(*client.Get(), target, empty);
            lock.lock();
            if (!stopped_ && !waiting_ && version == focusVersion_)
                PostMessageW(receiver_, message_, static_cast<WPARAM>(decision) | (empty ? typingEmptyField : 0), static_cast<LPARAM>(generation));
        }
        if (watching) client->RemoveFocusChangedEventHandler(events.Get());
    }
    CoUninitialize();
}

}
