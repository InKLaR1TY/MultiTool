#include "platform_internal.h"
#include "undo.h"
#include "shared/strings.h"
#include "text/text.h"

#include <shellapi.h>
#include <shlobj.h>
#include <ole2.h>
#include <richedit.h>
#include <uiautomation.h>
#include <wrl/implements.h>

#include <algorithm>
#include <cstring>
#include <cwctype>
#include <iostream>
#include <stdexcept>

namespace {

using namespace mt;
using namespace mt::platform;
using InputChord = mt::platform::Chord;

constexpr UINT editCommand = WM_APP;
constexpr UINT getFocus = WM_APP + 1;
constexpr UINT pasteCommand = WM_APP + 2;
constexpr UINT setFocus = WM_APP + 3;
constexpr UINT receivedLayout = WM_APP + 4;
constexpr UINT stall = WM_APP + 5;
constexpr UINT latePaste = WM_APP + 6;
constexpr UINT staleCopy = WM_APP + 7;
constexpr UINT lateCopy = WM_APP + 8;
constexpr wchar_t remoteTitle[] = L"MultiTool remote";
constexpr wchar_t remoteReady[] = L"Local\\MultiTool.Platform.Test.RemoteReady.";
enum ControlId { EditId = 1, PasswordId, LinesId, RichId, OpaqueId, HiddenId, BareId, ProvidedId, BrowserId };
constexpr std::array privacyFormats{
    L"ExcludeClipboardContentFromMonitorProcessing", L"CanIncludeInClipboardHistory", L"CanUploadToCloudClipboard"
};

WNDPROC originalEditProc = nullptr;
std::atomic<bool> copiesWholeLine = false;
std::atomic<unsigned> renderDelay = 0;
std::atomic<unsigned> lateCopies = 0;
std::array<std::atomic<unsigned>, 9> pressed{};

unsigned presses(InputChord chord) { return pressed[static_cast<std::size_t>(chord)]; }

unsigned allPresses() {
    unsigned total = 0;
    for (const auto& count : pressed) total += count;
    return total;
}

struct FakeElement {
    CONTROLTYPEID type = UIA_EditControlTypeId;
    std::wstring className;
    std::vector<std::wstring> ranges;
    bool readOnly = false;
};
FakeElement fake;

using Microsoft::WRL::ComPtr;
using Microsoft::WRL::RuntimeClass;
using Microsoft::WRL::RuntimeClassFlags;
using Microsoft::WRL::ClassicCom;

class FakeRange : public RuntimeClass<RuntimeClassFlags<ClassicCom>, ITextRangeProvider> {
public:
    explicit FakeRange(std::wstring text) : text_(std::move(text)) {}
    IFACEMETHODIMP Clone(ITextRangeProvider** result) override {
        return Microsoft::WRL::Make<FakeRange>(text_).CopyTo(result);
    }
    IFACEMETHODIMP Compare(ITextRangeProvider*, BOOL*) override { return E_NOTIMPL; }
    IFACEMETHODIMP CompareEndpoints(TextPatternRangeEndpoint, ITextRangeProvider*, TextPatternRangeEndpoint, int*) override {
        return E_NOTIMPL;
    }
    IFACEMETHODIMP ExpandToEnclosingUnit(TextUnit) override { return E_NOTIMPL; }
    IFACEMETHODIMP FindAttribute(TEXTATTRIBUTEID, VARIANT, BOOL, ITextRangeProvider**) override { return E_NOTIMPL; }
    IFACEMETHODIMP FindText(BSTR, BOOL, BOOL, ITextRangeProvider**) override { return E_NOTIMPL; }
    IFACEMETHODIMP GetAttributeValue(TEXTATTRIBUTEID, VARIANT*) override { return E_NOTIMPL; }
    IFACEMETHODIMP GetBoundingRectangles(SAFEARRAY**) override { return E_NOTIMPL; }
    IFACEMETHODIMP GetEnclosingElement(IRawElementProviderSimple**) override { return E_NOTIMPL; }
    IFACEMETHODIMP GetText(int, BSTR* result) override {
        *result = SysAllocString(text_.c_str());
        return S_OK;
    }
    IFACEMETHODIMP Move(TextUnit, int, int*) override { return E_NOTIMPL; }
    IFACEMETHODIMP MoveEndpointByUnit(TextPatternRangeEndpoint, TextUnit, int, int*) override { return E_NOTIMPL; }
    IFACEMETHODIMP MoveEndpointByRange(TextPatternRangeEndpoint, ITextRangeProvider*, TextPatternRangeEndpoint) override {
        return E_NOTIMPL;
    }
    IFACEMETHODIMP Select() override { return E_NOTIMPL; }
    IFACEMETHODIMP AddToSelection() override { return E_NOTIMPL; }
    IFACEMETHODIMP RemoveFromSelection() override { return E_NOTIMPL; }
    IFACEMETHODIMP ScrollIntoView(BOOL) override { return E_NOTIMPL; }
    IFACEMETHODIMP GetChildren(SAFEARRAY** result) override {
        *result = nullptr;
        return S_OK;
    }

private:
    std::wstring text_;
};

class FakeProvider : public RuntimeClass<RuntimeClassFlags<ClassicCom>, IRawElementProviderSimple, IValueProvider,
    ITextProvider> {
public:
    explicit FakeProvider(HWND window) : window_(window) {}
    IFACEMETHODIMP get_ProviderOptions(ProviderOptions* result) override {
        *result = ProviderOptions_ServerSideProvider;
        return S_OK;
    }
    IFACEMETHODIMP GetPatternProvider(PATTERNID id, IUnknown** result) override {
        *result = nullptr;
        if (id == UIA_ValuePatternId || (id == UIA_TextPatternId && !fake.ranges.empty())) {
            *result = static_cast<IRawElementProviderSimple*>(this);
            AddRef();
        }
        return S_OK;
    }
    IFACEMETHODIMP GetPropertyValue(PROPERTYID id, VARIANT* result) override {
        VariantInit(result);
        if (id == UIA_ControlTypePropertyId) {
            result->vt = VT_I4;
            result->lVal = fake.type;
        } else if (id == UIA_ClassNamePropertyId) {
            result->vt = VT_BSTR;
            result->bstrVal = SysAllocString(fake.className.c_str());
        }
        return S_OK;
    }
    IFACEMETHODIMP get_HostRawElementProvider(IRawElementProviderSimple** result) override {
        return UiaHostProviderFromHwnd(window_, result);
    }
    IFACEMETHODIMP SetValue(LPCWSTR) override { return E_NOTIMPL; }
    IFACEMETHODIMP get_Value(BSTR* result) override {
        *result = SysAllocString(L"");
        return S_OK;
    }
    IFACEMETHODIMP get_IsReadOnly(BOOL* result) override {
        *result = fake.readOnly;
        return S_OK;
    }
    IFACEMETHODIMP GetSelection(SAFEARRAY** result) override {
        *result = SafeArrayCreateVector(VT_UNKNOWN, 0, static_cast<ULONG>(fake.ranges.size()));
        for (LONG index = 0; index < static_cast<LONG>(fake.ranges.size()); ++index) {
            const auto range = Microsoft::WRL::Make<FakeRange>(fake.ranges[static_cast<std::size_t>(index)]);
            SafeArrayPutElement(*result, &index, range.Get());
        }
        return S_OK;
    }
    IFACEMETHODIMP GetVisibleRanges(SAFEARRAY**) override { return E_NOTIMPL; }
    IFACEMETHODIMP RangeFromChild(IRawElementProviderSimple*, ITextRangeProvider**) override { return E_NOTIMPL; }
    IFACEMETHODIMP RangeFromPoint(UiaPoint, ITextRangeProvider**) override { return E_NOTIMPL; }
    IFACEMETHODIMP get_DocumentRange(ITextRangeProvider**) override { return E_NOTIMPL; }
    IFACEMETHODIMP get_SupportedTextSelection(SupportedTextSelection* result) override {
        *result = SupportedTextSelection_Multiple;
        return S_OK;
    }

private:
    HWND window_;
};

LRESULT CALLBACK providedProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    if (message == WM_GETOBJECT && static_cast<long>(lParam) == static_cast<long>(UiaRootObjectId)) {
        const auto provider = Microsoft::WRL::Make<FakeProvider>(window);
        return UiaReturnRawElementProvider(window, wParam, lParam, provider.Get());
    }
    return DefWindowProcW(window, message, wParam, lParam);
}

LRESULT CALLBACK opaqueProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    if (message == WM_SETFOCUS) CreateCaret(window, nullptr, 1, 12);
    if (message == WM_KILLFOCUS) DestroyCaret();
    return DefWindowProcW(window, message, wParam, lParam);
}

LRESULT CALLBACK editProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    if (message == WM_INPUTLANGCHANGEREQUEST) {
        SetWindowLongPtrW(window, GWLP_USERDATA, lParam);
        return 0;
    }
    if (message == receivedLayout) return GetWindowLongPtrW(window, GWLP_USERDATA);
    return CallWindowProcW(originalEditProc, window, message, wParam, lParam);
}

void require(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}

class ChildProcess {
public:
    ChildProcess(const wchar_t* role, wchar_t* desktop) {
        wchar_t path[MAX_PATH]{};
        GetModuleFileNameW(nullptr, path, MAX_PATH);
        auto command = L"\"" + std::wstring(path) + L"\" " + role;
        STARTUPINFOW startup{};
        startup.cb = sizeof(startup);
        startup.lpDesktop = desktop;
        startup.dwFlags = STARTF_USESTDHANDLES;
        startup.hStdOutput = GetStdHandle(STD_OUTPUT_HANDLE);
        startup.hStdError = GetStdHandle(STD_ERROR_HANDLE);
        PROCESS_INFORMATION process{};
        if (!CreateProcessW(path, command.data(), nullptr, nullptr, TRUE, 0, nullptr, nullptr, &startup, &process)) {
            throw std::runtime_error("CreateProcess " + std::to_string(GetLastError()));
        }
        CloseHandle(process.hThread);
        process_ = WinHandle(process.hProcess);
    }
    ~ChildProcess() {
        if (WaitForSingleObject(process_.get(), 2000) == WAIT_TIMEOUT) TerminateProcess(process_.get(), 1);
    }
    HANDLE handle() const { return process_.get(); }
    int wait(DWORD timeout) const {
        DWORD code = 1;
        if (WaitForSingleObject(process_.get(), timeout) == WAIT_TIMEOUT) return 1;
        return GetExitCodeProcess(process_.get(), &code) ? static_cast<int>(code) : 1;
    }

private:
    WinHandle process_;
};

class ClipboardLock {
public:
    explicit ClipboardLock(HWND owner) { require(OpenClipboard(owner) != FALSE, "OpenClipboard"); }
    ~ClipboardLock() { CloseClipboard(); }
};

void setFormat(UINT format, const void* data, std::size_t size) {
    const auto memory = GlobalAlloc(GMEM_MOVEABLE, size);
    require(memory != nullptr, "GlobalAlloc");
    const auto destination = GlobalLock(memory);
    if (!destination) {
        GlobalFree(memory);
        throw std::runtime_error("GlobalLock");
    }
    std::memcpy(destination, data, size);
    GlobalUnlock(memory);
    if (!SetClipboardData(format, memory)) {
        GlobalFree(memory);
        throw std::runtime_error("SetClipboardData");
    }
}

void seed(HWND owner, std::wstring_view text) {
    const ClipboardLock lock(owner);
    require(EmptyClipboard() != FALSE, "EmptyClipboard");
    const std::wstring terminated(text);
    setFormat(CF_UNICODETEXT, terminated.c_str(), (text.size() + 1) * sizeof(wchar_t));
}

std::wstring clipboardText() {
    for (int attempt = 0; attempt < 100 && !OpenClipboard(nullptr); ++attempt) Sleep(5);
    CloseClipboard();
    const ClipboardLock lock(nullptr);
    const auto data = GetClipboardData(CF_UNICODETEXT);
    const auto text = static_cast<const wchar_t*>(GlobalLock(data));
    require(text, "Clipboard has no Unicode text");
    const std::wstring copy(text);
    GlobalUnlock(data);
    return copy;
}

std::atomic<bool> stopsAtPunctuation = false;

LPARAM lettersToBoundary(HWND edit) {
    wchar_t text[128]{};
    SendMessageW(edit, WM_GETTEXT, std::size(text), reinterpret_cast<LPARAM>(text));
    DWORD start = 0;
    SendMessageW(edit, EM_GETSEL, reinterpret_cast<WPARAM>(&start), 0);
    auto at = start;
    while (at && text[at - 1] == L' ') --at;
    const bool letters = at && std::iswalnum(text[at - 1]);
    while (at && text[at - 1] != L' ' && (std::iswalnum(text[at - 1]) != 0) == letters) --at;
    return static_cast<LPARAM>(start - at);
}

LRESULT moveCaret(HWND edit, InputChord chord, LPARAM count) {
    if (stopsAtPunctuation && chord == InputChord::LastWord) {
        chord = InputChord::SelectLeft;
        count = lettersToBoundary(edit);
    }
    BYTE saved[256]{};
    if (!GetKeyboardState(saved)) return FALSE;
    BYTE keyboard[256]{};
    if (chord == InputChord::LastWord || chord == InputChord::SelectLeft || chord == InputChord::SelectRight) keyboard[VK_SHIFT] = 0x80;
    if (chord == InputChord::LastWord) keyboard[VK_CONTROL] = 0x80;
    if (!SetKeyboardState(keyboard)) return FALSE;
    const auto key = chord == InputChord::Collapse || chord == InputChord::SelectRight ? VK_RIGHT : VK_LEFT;
    for (LPARAM index = 0; index < count; ++index) SendMessageW(edit, WM_KEYDOWN, key, 1);
    SetKeyboardState(saved);
    return TRUE;
}

HWND activeEdit(HWND window) {
    const auto focus = GetFocus();
    if (!focus || !IsChild(window, focus)) return nullptr;
    const auto id = GetDlgCtrlID(focus);
    return id == OpaqueId || id == BrowserId || id == BareId || id == ProvidedId ? GetDlgItem(window, HiddenId) : focus;
}

void copyWholeLine(HWND window) {
    const ClipboardLock lock(window);
    require(EmptyClipboard() != FALSE, "Empty clipboard for a line copy");
    constexpr wchar_t line[] = L"whole line\r\n";
    constexpr char mark = 1;
    setFormat(CF_UNICODETEXT, line, sizeof(line));
    setFormat(RegisterClipboardFormatW(L"MSDEVLineSelect"), &mark, sizeof(mark));
}

LRESULT CALLBACK foreignProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    if (message != WM_RENDERFORMAT) return DefWindowProcW(window, message, wParam, lParam);
    Sleep(renderDelay);
    if (wParam == CF_UNICODETEXT) {
        constexpr wchar_t text[] = L"rendered on demand";
        setFormat(CF_UNICODETEXT, text, sizeof(text));
    }
    return 0;
}

LRESULT CALLBACK windowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    switch (message) {
    case editCommand: {
        const auto edit = activeEdit(window);
        if (!edit) return FALSE;
        const auto chord = static_cast<InputChord>(wParam);
        ++pressed[static_cast<std::size_t>(chord)];
        if (chord == InputChord::Copy || chord == InputChord::CopyFallback) {
            DWORD start = 0, end = 0;
            SendMessageW(edit, EM_GETSEL, reinterpret_cast<WPARAM>(&start), reinterpret_cast<LPARAM>(&end));
            if (copiesWholeLine && start == end) {
                copyWholeLine(window);
                return TRUE;
            }
            SendMessageW(edit, WM_COPY, 0, 0);
            return TRUE;
        }
        if (chord == InputChord::Delete) {
            SendMessageW(edit, WM_CLEAR, 0, 0);
            return TRUE;
        }
        return moveCaret(edit, chord, lParam);
    }
    case getFocus:
        return reinterpret_cast<LRESULT>(GetFocus());
    case setFocus:
        SetFocus(reinterpret_cast<HWND>(lParam));
        return TRUE;
    case pasteCommand:
        for (const auto name : privacyFormats) {
            if (!IsClipboardFormatAvailable(RegisterClipboardFormatW(name))) return FALSE;
        }
        SendMessageW(activeEdit(window), WM_PASTE, 0, 0);
        return TRUE;
    case latePaste:
        SetTimer(window, latePaste, 60, nullptr);
        return TRUE;
    case WM_TIMER:
        KillTimer(window, wParam);
        if (wParam == latePaste) SendMessageW(activeEdit(window), WM_PASTE, 0, 0);
        else if (wParam == staleCopy) seed(window, L"stale");
        else if (wParam > lateCopy) SendMessageW(activeEdit(window), WM_COPY, 0, 0);
        else DestroyWindow(window);
        return 0;
    case stall:
        Sleep(static_cast<DWORD>(wParam));
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    case WM_CLOSE:
        DestroyWindow(window);
        return 0;
    default:
        return DefWindowProcW(window, message, wParam, lParam);
    }
}

struct Windows {
    HWND frame = nullptr, edit = nullptr, password = nullptr, lines = nullptr, rich = nullptr, opaque = nullptr,
        hidden = nullptr, bare = nullptr, provided = nullptr, browser = nullptr, foreign = nullptr;
};

Windows controls(HWND frame) {
    return {frame, GetDlgItem(frame, EditId), GetDlgItem(frame, PasswordId), GetDlgItem(frame, LinesId),
        GetDlgItem(frame, RichId), GetDlgItem(frame, OpaqueId), GetDlgItem(frame, HiddenId),
        GetDlgItem(frame, BareId), GetDlgItem(frame, ProvidedId), GetDlgItem(frame, BrowserId), nullptr};
}

void registerClass(const wchar_t* name, WNDPROC procedure) {
    WNDCLASSW type{};
    type.lpfnWndProc = procedure;
    type.hInstance = GetModuleHandleW(nullptr);
    type.lpszClassName = name;
    require(RegisterClassW(&type) != 0, "RegisterClass");
}

Windows makeWindows(const wchar_t* title) {
    const auto instance = GetModuleHandleW(nullptr);
    if (!LoadLibraryExW(L"msftedit.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32)) return {};
    registerClass(L"MultiTool.Platform.Test", windowProc);
    registerClass(L"MultiTool.Platform.Test.Opaque", opaqueProc);
    registerClass(L"Chrome_MultiToolTest", opaqueProc);
    registerClass(L"MultiTool.Platform.Test.Bare", DefWindowProcW);
    registerClass(L"MultiTool.Platform.Test.Provided", providedProc);
    registerClass(L"MultiTool.Platform.Test.Foreign", foreignProc);
    const HWND frame = CreateWindowW(L"MultiTool.Platform.Test", title, WS_OVERLAPPEDWINDOW,
        0, 0, 300, 300, nullptr, nullptr, instance, nullptr);
    if (!frame) return {};
    const auto child = [&](const wchar_t* type, DWORD style, ControlId id) {
        CreateWindowW(type, nullptr, WS_CHILD | WS_VISIBLE | style, 0, 32 * id, 260, 24, frame,
            reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), instance, nullptr);
    };
    child(L"EDIT", ES_AUTOHSCROLL, EditId);
    child(L"EDIT", ES_PASSWORD, PasswordId);
    child(L"EDIT", ES_MULTILINE | ES_AUTOVSCROLL, LinesId);
    child(L"RICHEDIT50W", ES_MULTILINE | ES_AUTOVSCROLL, RichId);
    child(L"MultiTool.Platform.Test.Opaque", 0, OpaqueId);
    child(L"EDIT", ES_AUTOHSCROLL, HiddenId);
    child(L"MultiTool.Platform.Test.Bare", 0, BareId);
    child(L"MultiTool.Platform.Test.Provided", 0, ProvidedId);
    child(L"Chrome_MultiToolTest", 0, BrowserId);
    auto windows = controls(frame);
    windows.foreign = CreateWindowW(L"MultiTool.Platform.Test.Foreign", nullptr, 0, 0, 0, 0, 0, HWND_MESSAGE,
        nullptr, instance, nullptr);
    if (!windows.edit || !windows.password || !windows.lines || !windows.rich || !windows.opaque ||
        !windows.hidden || !windows.bare || !windows.provided || !windows.browser || !windows.foreign) {
        DestroyWindow(frame);
        return {};
    }
    originalEditProc = reinterpret_cast<WNDPROC>(SetWindowLongPtrW(windows.edit, GWLP_WNDPROC,
        reinterpret_cast<LONG_PTR>(editProc)));
    ShowWindow(frame, SW_SHOWNOACTIVATE);
    SetActiveWindow(frame);
    SetFocus(windows.edit);
    return windows;
}

void runMessages() {
    MSG message{};
    while (GetMessageW(&message, nullptr, 0, 0) > 0) DispatchMessageW(&message);
}

int hostRemoteWindow(DWORD parent) {
    const HRESULT ole = OleInitialize(nullptr);
    const auto windows = makeWindows(remoteTitle);
    if (FAILED(ole) || !windows.frame) return 1;
    SetTimer(windows.frame, 1, 30000, nullptr);
    const WinHandle ready(OpenEventW(EVENT_MODIFY_STATE, FALSE,
        (remoteReady + std::to_wstring(parent)).c_str()));
    SetEvent(ready.get());
    runMessages();
    OleUninitialize();
    return 0;
}

class WindowFixture {
public:
    WindowFixture() {
        std::promise<Windows> ready;
        auto windows = ready.get_future();
        worker_ = std::jthread([ready = std::move(ready)]() mutable {
            const HRESULT ole = OleInitialize(nullptr);
            const auto created = makeWindows(L"MultiTool test");
            ready.set_value(created);
            if (created.frame) runMessages();
            if (created.foreign) DestroyWindow(created.foreign);
            if (SUCCEEDED(ole)) OleUninitialize();
        });
        handles = windows.get();
    }
    ~WindowFixture() { if (handles.frame) PostMessageW(handles.frame, WM_CLOSE, 0, 0); }
    Windows handles;

private:
    std::jthread worker_;
};

bool focused(FocusTarget target) {
    return reinterpret_cast<HWND>(SendMessageW(target.window, getFocus, 0, 0)) == target.focus;
}

bool send(FocusTarget target, InputChord chord, unsigned count, ULONG_PTR) {
    return focused(target) && SendMessageW(target.window, editCommand, static_cast<WPARAM>(chord), count);
}

bool paste(FocusTarget target, HWND, ULONG_PTR, Deadline) {
    return focused(target) && SendMessageW(target.window, pasteCommand, 0, 0);
}

FocusTarget targetFor(Windows windows, HWND edit) {
    DWORD process = 0;
    const DWORD thread = GetWindowThreadProcessId(edit, &process);
    return {windows.frame, edit, thread, process};
}

void select(Windows windows, HWND edit, const wchar_t* content, int start, int end) {
    SendMessageW(windows.frame, setFocus, 0, reinterpret_cast<LPARAM>(edit));
    const bool proxy = edit == windows.opaque || edit == windows.browser || edit == windows.bare || edit == windows.provided;
    const auto field = proxy ? windows.hidden : edit;
    SendMessageW(field, WM_SETTEXT, 0, reinterpret_cast<LPARAM>(content));
    SendMessageW(field, EM_SETSEL, start, end);
}

std::wstring readEdit(HWND edit) {
    wchar_t text[128]{};
    SendMessageW(edit, WM_GETTEXT, std::size(text), reinterpret_cast<LPARAM>(text));
    return text;
}

ReplaceOutcome run(Windows windows, HWND edit, const TextTransform& transform, bool layout = false) {
    ReplaceOptions options;
    options.layoutFix = layout;
    const auto target = targetFor(windows, edit);
    return replace(target, transform, options, {focused, send, paste});
}

void requireOk(const ReplaceOutcome& outcome) {
    if (!outcome.ok) throw std::runtime_error(outcome.errorKey);
    require(outcome.errorKey.empty(), "Text action completed with a warning");
}

bool sameFormat(UINT format, const void* expected, std::size_t size) {
    const auto handle = GetClipboardData(format);
    const auto data = GlobalLock(handle);
    if (!data) return false;
    const bool equal = GlobalSize(handle) >= size && std::memcmp(data, expected, size) == 0;
    GlobalUnlock(handle);
    return equal;
}

void supportedFormats(Windows windows) {
    const auto html = RegisterClipboardFormatW(L"HTML Format");
    const auto rtf = RegisterClipboardFormatW(L"Rich Text Format");
    constexpr char htmlData[] = "<b>test</b>";
    constexpr char rtfData[] = "{\\rtf1 test}";
    struct {
        BITMAPINFOHEADER header;
        DWORD pixel;
    } dib{{sizeof(BITMAPINFOHEADER), 1, 1, 1, 32, BI_RGB, 4, 0, 0, 0, 0}, 0x00AAFF00};
    std::wstring paths;
    for (int index = 0; index < 500; ++index) {
        paths += L"C:\\Тест файл " + std::to_wstring(index);
        paths.push_back(L'\0');
    }
    paths.push_back(L'\0');
    const DROPFILES drop{sizeof(DROPFILES), {}, FALSE, TRUE};
    const auto pathBytes = paths.size() * sizeof(wchar_t);
    std::vector<std::byte> list(sizeof(drop) + pathBytes);
    std::memcpy(list.data(), &drop, sizeof(drop));
    std::memcpy(list.data() + sizeof(drop), paths.data(), pathBytes);
    {
        constexpr wchar_t text[] = L"original";
        const ClipboardLock lock(windows.foreign);
        require(EmptyClipboard() != FALSE, "Empty mixed clipboard");
        setFormat(CF_UNICODETEXT, text, sizeof(text));
        setFormat(html, htmlData, sizeof(htmlData));
        setFormat(rtf, rtfData, sizeof(rtfData));
        setFormat(CF_DIB, &dib, sizeof(dib));
        setFormat(CF_HDROP, list.data(), list.size());
    }
    select(windows, windows.edit, L"тест мир", 0, 4);
    const auto result = run(windows, windows.edit, [](std::string text) -> std::optional<std::string> {
        require(text == "тест", "Selected Cyrillic text");
        return "привет";
    });
    requireOk(result);
    require(readEdit(windows.edit) == L"привет мир", "EDIT selection replacement");
    require(clipboardText() == L"original", "Original text restored");
    const ClipboardLock lock(nullptr);
    require(sameFormat(html, htmlData, sizeof(htmlData)), "Restored HTML");
    require(sameFormat(rtf, rtfData, sizeof(rtfData)), "Restored RTF");
    require(sameFormat(CF_DIB, &dib, sizeof(dib)), "Restored DIB");
    const auto files = static_cast<HDROP>(GetClipboardData(CF_HDROP));
    require(DragQueryFileW(files, 0xFFFFFFFF, nullptr, 0) == 500, "Restored file count");
    wchar_t last[64]{};
    DragQueryFileW(files, 499, last, static_cast<UINT>(std::size(last)));
    require(std::wstring_view(last) == L"C:\\Тест файл 499", "Restored Unicode filename");
    require(!IsClipboardFormatAvailable(RegisterClipboardFormatW(privacyFormats[0])),
        "Monitor exclusion leaked into original data");
    for (const auto name : {privacyFormats[1], privacyFormats[2]}) {
        require(IsClipboardFormatAvailable(RegisterClipboardFormatW(name)) != FALSE,
            "Restored data would enter the clipboard history again");
    }
}

void lastWordAndUndo(Windows windows) {
    seed(windows.foreign, L"before layout");
    select(windows, windows.edit, L"first ghbdtn", 12, 12);
    const auto result = run(windows, windows.edit, [](std::string text) -> std::optional<std::string> {
        require(text == "ghbdtn", "Selected last word");
        return "привет";
    }, true);
    requireOk(result);
    require(static_cast<bool>(result.undoLease), "Undo record was not armed");
    require(readEdit(windows.edit) == L"first привет", "EDIT last word replacement");
    require(clipboardText() == L"before layout", "Layout fix restored clipboard");
    const auto repeat = run(windows, windows.edit, {}, true);
    requireOk(repeat);
    require(repeat.undone && readEdit(windows.edit) == L"first ghbdtn", "Immediate repeat undo");
    require(clipboardText() == L"before layout", "Layout undo restored clipboard");
}

std::optional<std::string> toRussian(std::string text) {
    if (text == "ghbdtn") return "привет";
    if (text == "vbh") return "мир";
    if (text == "ghbdtn\r\nvbh") return "привет\r\nмир";
    return {};
}

void movedCaretIsNotUndone(Windows windows) {
    seed(windows.foreign, L"before stale undo");
    select(windows, windows.edit, L"ghbdtn", 0, 6);
    requireOk(run(windows, windows.edit, toRussian, true));
    SendMessageW(windows.edit, EM_SETSEL, 0, 0);
    const auto repeat = run(windows, windows.edit, toRussian, true);
    require(!repeat.ok && repeat.errorKey == "error.platform.no_selection", "Moved caret must start a new correction");
    require(readEdit(windows.edit) == L"привет", "Stale undo changed text");
    require(SendMessageW(windows.edit, EM_GETSEL, 0, 0) == 0, "Failed correction moved the caret");
    require(clipboardText() == L"before stale undo", "Failed correction lost the clipboard");
}

void typingAfterCorrection(Windows windows) {
    seed(windows.foreign, L"before typing");
    select(windows, windows.edit, L"ghbdtn", 0, 6);
    const auto first = run(windows, windows.edit, toRussian, true);
    requireOk(first);
    require(static_cast<bool>(first.undoLease), "First undo record");
    SendMessageW(windows.edit, EM_REPLACESEL, FALSE, reinterpret_cast<LPARAM>(L" vbh"));
    const auto second = run(windows, windows.edit, toRussian, true);
    requireOk(second);
    require(!second.undone && readEdit(windows.edit) == L"привет мир", "Next word was not corrected");
    require(static_cast<bool>(second.undoLease), "Undo was not armed again while the first record is alive");
    const auto third = run(windows, windows.edit, toRussian, true);
    requireOk(third);
    require(third.undone && readEdit(windows.edit) == L"привет vbh", "Second correction was not undone");
}

void multilineUndo(Windows windows) {
    for (const auto field : {windows.lines, windows.rich}) {
        seed(windows.foreign, L"before lines");
        select(windows, field, L"так ghbdtn\r\nvbh", 4, -1);
        const auto result = run(windows, field, [](std::string text) -> std::optional<std::string> {
            require(text.starts_with("ghbdtn\r"), "Selected lines");
            return "привет\r\nмир";
        }, true);
        requireOk(result);
        require(readEdit(field) == L"так привет\r\nмир", "Lines were not replaced");
        require(static_cast<bool>(result.undoLease), "Undo was not armed for several lines");
        const auto repeat = run(windows, field, toRussian, true);
        requireOk(repeat);
        require(repeat.undone && readEdit(field) == L"так ghbdtn\r\nvbh", "Several lines were not restored");
        require(clipboardText() == L"before lines", "Clipboard after a multi-line undo");
    }
}

void password(Windows windows) {
    seed(windows.foreign, L"original");
    const auto sequence = GetClipboardSequenceNumber();
    select(windows, windows.password, L"fixture input", 0, 13);
    const auto result = run(windows, windows.password, {}, true);
    require(!result.ok && result.errorKey == "error.platform.password", "Password refusal");
    require(GetClipboardSequenceNumber() == sequence, "Password attempt touched clipboard");
}

void privateOnly(Windows windows) {
    {
        const ClipboardLock lock(windows.foreign);
        require(EmptyClipboard() != FALSE, "Empty clipboard before private-only case");
        constexpr char data[] = "fixture format";
        setFormat(RegisterClipboardFormatW(L"MultiTool.Platform.Test.Private"), data, sizeof(data));
    }
    const auto sequence = GetClipboardSequenceNumber();
    select(windows, windows.edit, L"hello", 0, 5);
    const auto result = run(windows, windows.edit, {}, true);
    require(!result.ok && result.errorKey == "error.platform.clipboard_unsupported", "Private-only refusal");
    require(GetClipboardSequenceNumber() == sequence, "Private-only clipboard was modified");
}

void foreignCopy(Windows windows) {
    seed(windows.foreign, L"old");
    select(windows, windows.edit, L"hello", 0, 5);
    const auto result = run(windows, windows.edit, [&](std::string) {
        seed(windows.foreign, L"foreign copy");
        return "new";
    });
    require(!result.ok && result.errorKey == "error.platform.clipboard_changed", "Foreign clipboard change refusal");
    require(readEdit(windows.edit) == L"hello", "Foreign copy must abort pending paste");
    require(clipboardText() == L"foreign copy", "Foreign clipboard was overwritten");
}

void focusChange(Windows windows) {
    seed(windows.foreign, L"original");
    select(windows, windows.edit, L"hello", 0, 5);
    const auto result = run(windows, windows.edit, [&](std::string) {
        SendMessageW(windows.frame, setFocus, 0, reinterpret_cast<LPARAM>(windows.password));
        return "new";
    });
    require(!result.ok && result.errorKey == "error.platform.focus" && result.text == "new", "Focus change refusal");
    require(readEdit(windows.edit) == L"hello", "Focus change modified EDIT");
    require(clipboardText() == L"original", "Focus change did not restore clipboard");
}

bool pasteThenForeignCopy(FocusTarget target, HWND owner, ULONG_PTR tag, Deadline deadline) {
    if (!paste(target, owner, tag, deadline)) return false;
    seed(target.window, L"copied after paste");
    return true;
}

void copyAfterPaste(Windows windows) {
    seed(windows.foreign, L"original");
    select(windows, windows.edit, L"hello", 0, 5);
    const auto target = targetFor(windows, windows.edit);
    const auto result = replace(target, [](std::string) { return "new"; }, {},
        {focused, send, pasteThenForeignCopy});
    requireOk(result);
    require(readEdit(windows.edit) == L"new", "Paste did not reach the EDIT");
    require(clipboardText() == L"copied after paste", "Clipboard copy after paste was overwritten");
}

void layoutNotification(Windows windows) {
    select(windows, windows.edit, L"", 0, 0);
    const auto target = targetFor(windows, windows.edit);
    const auto original = GetKeyboardLayout(target.thread);
    const auto sample = reinterpret_cast<HKL>(reinterpret_cast<UINT_PTR>(original) ^ 0x10000);
    requestLayout(target, sample);
    const auto deadline = Clock::now() + 100ms;
    LRESULT message = 0;
    do {
        message = SendMessageW(windows.edit, receivedLayout, 0, 0);
        if (message == reinterpret_cast<LRESULT>(sample)) break;
        Sleep(1);
    } while (Clock::now() < deadline);
    require(message == reinterpret_cast<LRESULT>(sample), "WM_INPUTLANGCHANGEREQUEST was not delivered");
    require(GetKeyboardLayout(target.thread) == original, "Fixture refusal changed layout");
}

void automationSelection(Windows windows) {
    select(windows, windows.edit, L"тест UIA", 0, 4);
    const auto native = inspectSelection(targetFor(windows, windows.edit), Clock::now() + 3s);
    require(native.knownSelection && native.text == "тест", "EDIT selection");
    select(windows, windows.rich, L"тест UIA", 5, 8);
    const auto automation = inspectSelection(targetFor(windows, windows.rich), Clock::now() + 3s);
    require(automation.knownSelection && automation.text == "UIA", "UI Automation selection");
    require(!automation.element.empty(), "Selection did not come from UI Automation");
}

void richEditLayout(Windows windows) {
    seed(windows.foreign, L"before rich edit");
    select(windows, windows.rich, L"first ghbdtn", 12, 12);
    const auto result = run(windows, windows.rich, toRussian, true);
    requireOk(result);
    require(readEdit(windows.rich) == L"first привет", "Rich edit last word");
    require(static_cast<bool>(result.undoLease), "Rich edit undo was not armed through UI Automation");
    const auto repeat = run(windows, windows.rich, toRussian, true);
    requireOk(repeat);
    require(repeat.undone && readEdit(windows.rich) == L"first ghbdtn", "Rich edit undo");
    require(clipboardText() == L"before rich edit", "Rich edit clipboard");
}

void contextText(Windows windows) {
    for (const auto field : {windows.edit, windows.rich}) {
        select(windows, field, L"тест контекста", 5, 14);
        const auto context = readContext(windows.frame, {}, 3s);
        require(context.kind == ContextKind::Text && context.text == "контекста", "Context text");
    }
    select(windows, windows.password, L"fixture input", 0, 13);
    require(readContext(windows.frame, {}, 3s).kind == ContextKind::None, "Context exposed a password field");
}

void hiddenSelection(Windows windows) {
    seed(windows.foreign, L"before opaque");
    select(windows, windows.opaque, L"one two", 0, 3);
    requireOk(run(windows, windows.opaque, [](std::string text) -> std::optional<std::string> {
        require(text == "one", "Text through the clipboard");
        return "1";
    }));
    require(readEdit(windows.hidden) == L"1 two", "Opaque control replacement");
    select(windows, windows.opaque, L"first ghbdtn", 12, 12);
    requireOk(run(windows, windows.opaque, toRussian, true));
    require(readEdit(windows.hidden) == L"first привет", "Opaque control last word");
    require(clipboardText() == L"before opaque", "Opaque control clipboard");
}

void wholeLineCopy(Windows windows) {
    copiesWholeLine = true;
    seed(windows.foreign, L"before line");
    select(windows, windows.opaque, L"first ghbdtn", 12, 12);
    const auto layout = run(windows, windows.opaque, toRussian, true);
    const auto layoutText = readEdit(windows.hidden);
    select(windows, windows.opaque, L"first ghbdtn", 12, 12);
    const auto other = run(windows, windows.opaque, [](std::string) { return "changed"; });
    copiesWholeLine = false;
    requireOk(layout);
    require(layoutText == L"first привет", "A line copied without selection was pasted back");
    require(!other.ok && other.errorKey == "error.platform.no_selection", "A line copy is not a selection");
    require(readEdit(windows.hidden) == L"first ghbdtn", "Line copy changed the text");
    require(clipboardText() == L"before line", "Line copy clipboard");
}

bool readByManagerThenPaste(FocusTarget target, HWND, ULONG_PTR, Deadline) {
    std::thread([] { clipboardText(); }).detach();
    Sleep(1);
    return PostMessageW(target.window, latePaste, 0, 0) != FALSE;
}

void clipboardManager(Windows windows) {
    for (const auto field : {windows.edit, windows.opaque}) {
        seed(windows.foreign, L"original");
        select(windows, field, L"hello", 0, 5);
        const auto result = replace(targetFor(windows, field), [](std::string) { return "new"; }, {},
            {focused, send, readByManagerThenPaste});
        Sleep(100);
        requireOk(result);
        require(readEdit(field == windows.opaque ? windows.hidden : field) == L"new",
            "Clipboard was restored before the application pasted");
        require(clipboardText() == L"original", "Clipboard after a manager read");
    }
}

bool lagsBehind(FocusTarget target, InputChord chord, unsigned count, ULONG_PTR tag) {
    static UINT next = 0;
    if (chord != InputChord::Copy) return send(target, chord, count, tag);
    const bool first = lateCopies++ == 0;
    next = first ? staleCopy : lateCopy + next % 8 + 1;
    return SetTimer(target.window, next, 250, nullptr) != 0;
}

void laggingApplication(Windows windows) {
    seed(windows.foreign, L"before late copy");
    select(windows, windows.opaque, L"first ghbdtn", 12, 12);
    lateCopies = 0;
    const auto result = replace(targetFor(windows, windows.opaque), toRussian, {.layoutFix = true},
        {focused, lagsBehind, paste});
    Sleep(300);
    require(!result.ok && result.errorKey == "error.platform.timeout", "Stale copy was taken for the last word");
    require(readEdit(windows.hidden) == L"first ghbdtn", "Stale copy was pasted");
    require(clipboardText() == L"before late copy", "Late copies replaced the original clipboard");
    select(windows, windows.opaque, L"vbh", 0, 3);
    lateCopies = 1;
    requireOk(replace(targetFor(windows, windows.opaque), toRussian, {}, {focused, lagsBehind, paste}));
    require(readEdit(windows.hidden) == L"мир", "Slow copy was not awaited");
}

void delayedOriginal(Windows windows) {
    const auto publish = [&] {
        const auto broken = RegisterClipboardFormatW(L"HTML Format");
        const ClipboardLock lock(windows.foreign);
        require(EmptyClipboard() != FALSE, "Empty clipboard before delayed formats");
        SetClipboardData(CF_UNICODETEXT, nullptr);
        SetClipboardData(broken, nullptr);
    };
    SendMessageW(windows.frame, setFocus, 0, reinterpret_cast<LPARAM>(windows.edit));
    publish();
    select(windows, windows.edit, L"hello", 0, 5);
    const auto result = run(windows, windows.edit, [](std::string) { return "new"; });
    require(result.ok && result.errorKey == "error.platform.clipboard_partial", "Unavailable delayed format");
    require(readEdit(windows.edit) == L"new", "Replacement with delayed originals");
    require(clipboardText() == L"rendered on demand", "Delayed text was not restored");
}

void fileCutSurvives(Windows windows) {
    const auto effect = RegisterClipboardFormatW(L"Preferred DropEffect");
    constexpr DWORD move = 2;
    {
        const ClipboardLock lock(windows.foreign);
        require(EmptyClipboard() != FALSE, "Empty clipboard before cut");
        setFormat(effect, &move, sizeof(move));
    }
    select(windows, windows.edit, L"hello", 0, 5);
    requireOk(run(windows, windows.edit, [](std::string) { return "new"; }));
    const ClipboardLock lock(nullptr);
    require(sameFormat(effect, &move, sizeof(move)), "Cut files would be pasted as a copy");
}

struct Remote {
    explicit Remote() : ready(CreateEventW(nullptr, TRUE, FALSE,
        (remoteReady + std::to_wstring(GetCurrentProcessId())).c_str())),
        process((L"--host " + std::to_wstring(GetCurrentProcessId())).c_str(), nullptr) {
        require(WaitForSingleObject(ready.get(), 5000) == WAIT_OBJECT_0, "Remote window");
        windows = controls(FindWindowW(L"MultiTool.Platform.Test", remoteTitle));
        require(windows.edit != nullptr, "Remote controls");
    }
    ~Remote() { PostMessageW(windows.frame, WM_CLOSE, 0, 0); }
    WinHandle ready;
    ChildProcess process;
    Windows windows;
};

void setRemoteText(HWND field, const wchar_t* text, int start, int end) {
    SendMessageW(field, WM_SETTEXT, 0, reinterpret_cast<LPARAM>(text));
    SendMessageW(field, EM_SETSEL, start, end);
}

void anotherProcess(Windows local) {
    const Remote remote;
    const auto windows = remote.windows;
    for (const auto field : {windows.edit, windows.rich}) {
        seed(local.foreign, L"before remote");
        SendMessageW(windows.frame, setFocus, 0, reinterpret_cast<LPARAM>(field));
        setRemoteText(field, L"тест соседа", 5, 11);
        const auto selection = inspectSelection(targetFor(windows, field), Clock::now() + 3s);
        require(selection.knownSelection && selection.text == "соседа", "Selection of another process");
        setRemoteText(field, L"first ghbdtn", 12, 12);
        const auto result = run(windows, field, toRussian, true);
        requireOk(result);
        require(readEdit(field) == L"first привет", "Replacement in another process");
        require(static_cast<bool>(result.undoLease), "Undo in another process");
        const auto repeat = run(windows, field, toRussian, true);
        requireOk(repeat);
        require(repeat.undone && readEdit(field) == L"first ghbdtn", "Undo result in another process");
        require(clipboardText() == L"before remote", "Clipboard after another process");
    }
}

bool alwaysFocused(FocusTarget) { return true; }
bool acceptedChord(FocusTarget, InputChord, unsigned, ULONG_PTR) { return true; }
bool acceptedPaste(FocusTarget, HWND, ULONG_PTR, Deadline) { return true; }

void hungApplication(Windows local) {
    const Remote remote;
    const auto windows = remote.windows;
    for (const auto field : {windows.edit, windows.rich}) {
        seed(local.foreign, L"before hang");
        SendMessageW(windows.frame, setFocus, 0, reinterpret_cast<LPARAM>(field));
        setRemoteText(field, L"hello", 0, 5);
        const auto target = targetFor(windows, field);
        PostMessageW(windows.frame, stall, 5000, 0);
        Sleep(20);
        const auto started = Clock::now();
        const auto selection = inspectSelection(target, started + 100ms);
        const auto inspected = Clock::now() - started;
        const auto result = replace(target, toRussian, {}, {alwaysFocused, acceptedChord, acceptedPaste});
        const auto total = Clock::now() - started;
        require(!selection.knownSelection && inspected < 1s, "Hung selection read exceeded its deadline");
        require(!result.ok && total < 4s, "Hung replacement exceeded its budget");
        SendMessageW(field, WM_NULL, 0, 0);
        require(readEdit(field) == L"hello", "Hung application changed");
        require(clipboardText() == L"before hang", "Clipboard after a hung application");
    }
}

void slowClipboardOwner(Windows windows) {
    {
        const ClipboardLock lock(windows.foreign);
        require(EmptyClipboard() != FALSE, "Empty clipboard before a slow owner");
        SetClipboardData(CF_UNICODETEXT, nullptr);
    }
    const auto target = targetFor(windows, windows.edit);
    select(windows, windows.edit, L"hello", 0, 5);
    renderDelay = 3000;
    const auto started = Clock::now();
    const auto result = replace(target, toRussian, {}, {alwaysFocused, acceptedChord, acceptedPaste});
    const auto elapsed = Clock::now() - started;
    renderDelay = 0;
    require(!result.ok && result.errorKey == "error.platform.clipboard_busy", "Slow clipboard owner");
    require(elapsed < 2s, "Slow clipboard owner exceeded the snapshot deadline");
    SendMessageW(windows.foreign, WM_NULL, 0, 0);
    require(clipboardText() == L"rendered on demand", "Slow clipboard owner lost its data");
    require(readEdit(windows.edit) == L"hello", "Slow clipboard owner changed the field");
}

void elementOwnership(Windows windows) {
    const FocusTarget frame{windows.frame, windows.frame, 1, GetCurrentProcessId()};
    require(ownsElement(frame, frame.process, windows.edit), "Element in a child window of the focus");
    require(ownsElement(frame, frame.process, nullptr), "Element without a window");
    require(!ownsElement(frame, frame.process + 4, nullptr), "Element of another process");
    const auto edit = targetFor(windows, windows.edit);
    require(!ownsElement(edit, edit.process, windows.password), "Element in a sibling window");
}

void terminals(Windows windows) {
    registerClass(L"mintty", DefWindowProcW);
    const auto terminal = CreateWindowW(L"mintty", nullptr, WS_OVERLAPPEDWINDOW, 0, 0, 10, 10, nullptr, nullptr,
        GetModuleHandleW(nullptr), nullptr);
    const auto result = replaceSelection(terminal, toRussian);
    DestroyWindow(terminal);
    require(!result.ok && result.errorKey == "error.platform.excluded", "Terminal was not excluded");
    require(!isTerminalWindow(windows.frame), "Ordinary window treated as a terminal");
}

struct CpuTimes {
    ULARGE_INTEGER idle{}, kernel{}, user{};
    CpuTimes() {
        GetSystemTimes(reinterpret_cast<FILETIME*>(&idle), reinterpret_cast<FILETIME*>(&kernel),
            reinterpret_cast<FILETIME*>(&user));
    }
    bool busySince(const CpuTimes& before) const {
        const auto total = kernel.QuadPart - before.kernel.QuadPart + user.QuadPart - before.user.QuadPart;
        return (idle.QuadPart - before.idle.QuadPart) * 5 < total;
    }
};

Clock::time_point pastedAt;

bool timedPaste(FocusTarget target, HWND source, ULONG_PTR tag, Deadline deadline) {
    const bool sent = paste(target, source, tag, deadline);
    pastedAt = Clock::now();
    return sent;
}

void layoutTiming(Windows windows) {
    const CpuTimes before;
    const std::pair<const char*, HWND> fields[]{
        {"native edit", windows.edit}, {"rich edit through UI Automation", windows.rich},
        {"unknown control through the clipboard", windows.opaque}
    };
    bool fast = true;
    for (const auto& [name, field] : fields) {
        std::vector<long long> times, totals;
        for (int index = 0; index < 15; ++index) {
            seed(windows.foreign, L"before timing");
            select(windows, field, L"first ghbdtn", 12, 12);
            const auto started = Clock::now();
            const auto result = replace(targetFor(windows, field), toRussian, {.layoutFix = true},
                {focused, send, timedPaste});
            times.push_back(std::chrono::duration_cast<std::chrono::milliseconds>(pastedAt - started).count());
            totals.push_back(std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - started).count());
            requireOk(result);
        }
        std::ranges::sort(times);
        std::ranges::sort(totals);
        std::cout << "TIME " << name << ": median " << times[times.size() / 2] << " ms, max " << times.back() <<
            " ms, with the clipboard restored " << totals[totals.size() / 2] << " ms\n";
        fast &= times[times.size() / 2] < 250;
    }
    if (CpuTimes().busySince(before)) {
        std::cout << "TIME limit not judged: the processor was busy" << std::endl;
        return;
    }
    require(fast, "Layout correction takes 250 ms or more");
}

void pasteDeadline(Windows windows) {
    seed(windows.foreign, L"original");
    select(windows, windows.edit, L"hello", 0, 5);
    ReplaceOptions options;
    options.budget = 350ms;
    const auto result = replace(targetFor(windows, windows.edit), [](std::string) { return "new"; }, options,
        {focused, send, [](FocusTarget, HWND, ULONG_PTR, Deadline) { return true; }});
    if (result.ok || result.errorKey != "error.platform.paste_timeout") {
        throw std::runtime_error("Missing paste read was reported as '" + result.errorKey + "'");
    }
    require(readEdit(windows.edit) == L"hello", "Timed-out paste changed the field");
    require(clipboardText() == L"original", "Timed-out paste did not restore the clipboard");
}

void virtualFilesAreNotSacrificed(Windows windows) {
    constexpr DWORD effect = 1;
    const FILEGROUPDESCRIPTORW group{1, {}};
    constexpr char content[] = "attachment";
    {
        const ClipboardLock lock(windows.foreign);
        require(EmptyClipboard() != FALSE, "Empty clipboard before virtual files");
        setFormat(RegisterClipboardFormatW(L"FileGroupDescriptorW"), &group, sizeof(group));
        setFormat(RegisterClipboardFormatW(L"FileContents"), content, sizeof(content));
        setFormat(RegisterClipboardFormatW(L"Preferred DropEffect"), &effect, sizeof(effect));
    }
    select(windows, windows.edit, L"ghbdtn", 0, 6);
    const auto result = run(windows, windows.edit, toRussian);
    const ClipboardLock lock(nullptr);
    std::cout << "NOTE virtual files: ok=" << result.ok << " key=" << result.errorKey << '\n';
    require(IsClipboardFormatAvailable(RegisterClipboardFormatW(L"FileGroupDescriptorW")) != FALSE,
        "Copied remote or attached files were wiped from the clipboard");
}

void explorerFileCopy(Windows windows) {
    wchar_t path[MAX_PATH]{};
    GetModuleFileNameW(nullptr, path, MAX_PATH);
    PIDLIST_ABSOLUTE item = nullptr;
    require(SUCCEEDED(OleInitialize(nullptr)), "OleInitialize");
    require(SUCCEEDED(SHParseDisplayName(path, nullptr, &item, 0, nullptr)), "SHParseDisplayName");
    IShellFolder* folder = nullptr;
    PCUITEMID_CHILD child = nullptr;
    IDataObject* data = nullptr;
    const bool ready = SUCCEEDED(SHBindToParent(item, IID_PPV_ARGS(&folder), &child)) &&
        SUCCEEDED(folder->GetUIObjectOf(nullptr, 1, &child, __uuidof(IDataObject), nullptr,
            reinterpret_cast<void**>(&data))) && SUCCEEDED(OleSetClipboard(data)) && SUCCEEDED(OleFlushClipboard());
    if (data) data->Release();
    if (folder) folder->Release();
    CoTaskMemFree(item);
    OleUninitialize();
    require(ready, "Shell data object on the clipboard");
    {
        const ClipboardLock lock(nullptr);
        std::cout << "NOTE file copy formats:";
        for (UINT format = EnumClipboardFormats(0); format; format = EnumClipboardFormats(format)) {
            char name[80]{};
            if (!GetClipboardFormatNameA(format, name, 80)) sprintf_s(name, "#%u", format);
            std::cout << " [" << name << ']';
        }
        std::cout << '\n';
    }
    select(windows, windows.edit, L"ghbdtn", 0, 6);
    requireOk(run(windows, windows.edit, toRussian));
}

bool pasteAfterStall(FocusTarget target, HWND, ULONG_PTR, Deadline) {
    PostMessageW(target.window, stall, 2600, 0);
    return PostMessageW(target.window, latePaste, 0, 0) != FALSE;
}

void latePasteMustNotInsertOldClipboard(Windows windows) {
    seed(windows.foreign, L"PRIVATE");
    select(windows, windows.edit, L"hello", 0, 5);
    const auto result = replace(targetFor(windows, windows.edit), [](std::string) { return "new"; }, {},
        {focused, send, pasteAfterStall});
    Sleep(3000);
    const auto text = readEdit(windows.edit);
    std::cout << "NOTE late paste: '" << wideToUtf8(text).value_or("?") << "' key=" << result.errorKey << '\n';
    require(text == L"hello" || text == L"new", "The previous clipboard was pasted over the selection");
}

std::atomic<bool> switchedAway = false;

void focusLostAfterPasteKey(Windows windows) {
    seed(windows.foreign, L"PRIVATE");
    select(windows, windows.edit, L"hello", 0, 5);
    switchedAway = false;
    const auto result = replace(targetFor(windows, windows.edit), [](std::string) { return "new"; }, {},
        {[](FocusTarget target) { return !switchedAway && focused(target); }, send,
            [](FocusTarget target, HWND, ULONG_PTR, Deadline) {
                switchedAway = true;
                return PostMessageW(target.window, latePaste, 0, 0) != FALSE;
            }});
    Sleep(300);
    const auto text = readEdit(windows.edit);
    std::cout << "NOTE focus lost after paste key: '" << wideToUtf8(text).value_or("?") << "' key=" << result.errorKey << '\n';
    require(text == L"hello" || text == L"new", "The previous clipboard was pasted over the selection");
}

void lateCopyMustNotReplaceClipboard(Windows windows) {
    seed(windows.foreign, L"original");
    select(windows, windows.opaque, L"hello", 0, 5);
    const auto result = replace(targetFor(windows, windows.opaque), [](std::string) { return "new"; }, {},
        {focused, [](FocusTarget target, InputChord chord, unsigned count, ULONG_PTR) {
            PostMessageW(target.window, stall, 900, 0);
            return PostMessageW(target.window, editCommand, static_cast<WPARAM>(chord), count) != FALSE;
        }, paste});
    Sleep(1200);
    std::cout << "NOTE late copy: key=" << result.errorKey << '\n';
    require(clipboardText() == L"original", "A slow copy replaced the original clipboard for good");
}

void wordWithPunctuationKeys(Windows windows) {
    for (const auto field : {windows.edit, windows.rich}) {
        seed(windows.foreign, L"original");
        select(windows, field, L"first hf,jnf", 12, 12);
        std::string taken;
        const auto result = run(windows, field, [&](std::string text) -> std::optional<std::string> {
            taken = std::move(text);
            return taken == "hf,jnf" ? "работа" : "ота";
        }, true);
        std::cout << "NOTE last word taken: '" << taken << "'\n";
        require(result.ok && taken == "hf,jnf", "Only a part of the mistyped word was converted");
    }
}

void readOnlyStillGivesResult(Windows windows) {
    seed(windows.foreign, L"original");
    select(windows, windows.edit, L"hello", 0, 5);
    SendMessageW(windows.edit, EM_SETREADONLY, TRUE, 0);
    const auto result = run(windows, windows.edit, [](std::string) { return "HELLO"; });
    SendMessageW(windows.edit, EM_SETREADONLY, FALSE, 0);
    require(!result.ok && result.errorKey == "error.platform.read_only", "Read-only refusal");
    require(result.text == "HELLO", "Read-only text gave no result to show");
}

void plainPasteAtCaret(Windows windows) {
    seed(windows.foreign, L"plain");
    select(windows, windows.edit, L"hello ", 6, 6);
    const auto result = replace(targetFor(windows, windows.edit), [](std::string) { return "plain"; }, {.insert = true},
        {focused, send, paste});
    std::cout << "NOTE plain paste at the caret: key=" << result.errorKey << '\n';
    require(result.ok && readEdit(windows.edit) == L"hello plain", "Plain paste does nothing without a selection");
}

void handleLeaks(Windows windows) {
    DWORD before = 0, after = 0;
    const auto cycle = [&](int count) {
        for (int index = 0; index < count; ++index) {
            const auto field = index % 2 ? windows.rich : windows.opaque;
            seed(windows.foreign, L"before");
            select(windows, field, L"first ghbdtn", 12, 12);
            requireOk(run(windows, field, toRussian, true));
        }
    };
    cycle(10);
    GetProcessHandleCount(GetCurrentProcess(), &before);
    const auto user = GetGuiResources(GetCurrentProcess(), GR_USEROBJECTS);
    cycle(200);
    GetProcessHandleCount(GetCurrentProcess(), &after);
    std::cout << "NOTE handles " << before << " -> " << after << ", user objects " << user << " -> "
        << GetGuiResources(GetCurrentProcess(), GR_USEROBJECTS) << '\n';
    require(after < before + 50, "Handles leak");
}

void nothingPressed(const ReplaceOutcome& result, std::string_view key, unsigned before, DWORD sequence,
    const char* message) {
    if (result.ok || result.errorKey != key) throw std::runtime_error(std::string(message) + ": " + result.errorKey);
    require(allPresses() == before, "Keys were sent where nothing may be touched");
    require(GetClipboardSequenceNumber() == sequence, "Clipboard was touched where nothing may be touched");
}

void unidentifiedField(Windows windows) {
    seed(windows.foreign, L"original");
    select(windows, windows.bare, L"first ghbdtn", 12, 12);
    const auto before = allPresses();
    const auto sequence = GetClipboardSequenceNumber();
    nothingPressed(run(windows, windows.bare, toRussian, true), "error.platform.no_selection", before, sequence,
        "Layout fix in an unidentified field");
    select(windows, windows.bare, L"one two", 0, 3);
    requireOk(run(windows, windows.bare, [](std::string) { return "1"; }));
    require(readEdit(windows.hidden) == L"1 two", "Selected text of an unidentified field");
}

void automationRefusals(Windows windows) {
    seed(windows.foreign, L"original");
    select(windows, windows.provided, L"first ghbdtn", 12, 12);
    const auto refuse = [&](FakeElement element, std::string_view key, bool layout, const char* message) {
        fake = std::move(element);
        const auto before = allPresses();
        const auto sequence = GetClipboardSequenceNumber();
        const auto result = run(windows, windows.provided, toRussian, layout);
        fake = {};
        nothingPressed(result, key, before, sequence, message);
    };
    for (const bool layout : {false, true}) {
        refuse({UIA_EditControlTypeId, L"xterm-helper-textarea"}, "error.platform.excluded", layout, "Editor terminal");
        refuse({UIA_CustomControlTypeId, L"TermControl"}, "error.platform.excluded", layout, "Terminal control");
        refuse({UIA_EditControlTypeId, L"", {L"ghbdtn", L"vbh"}}, "error.platform.multiple", layout, "Two selections");
        refuse({UIA_ListItemControlTypeId}, "error.platform.no_selection", layout, "List item");
        refuse({UIA_TreeItemControlTypeId, L"", {L""}}, "error.platform.no_selection", layout, "Tree item");
        refuse({UIA_DocumentControlTypeId, L"", {L"ghbdtn"}, true}, "error.platform.read_only", layout, "Read-only page");
    }
}

bool ignoresControlInsert(FocusTarget target, InputChord chord, unsigned count, ULONG_PTR tag) {
    return chord == InputChord::Copy || send(target, chord, count, tag);
}

void controlCOnlyInTextFields(Windows windows) {
    const auto upper = [](std::string) { return "1"; };
    seed(windows.foreign, L"original");
    for (const auto field : {windows.bare, windows.opaque}) {
        select(windows, field, L"one two", 0, 3);
        const auto before = presses(InputChord::CopyFallback);
        const auto refused = replace(targetFor(windows, field), upper, {}, {focused, ignoresControlInsert, paste});
        require(!refused.ok && refused.errorKey == "error.platform.no_selection", "Field without an answer");
        require(presses(InputChord::CopyFallback) == before, "Ctrl+C was sent to an unidentified field");
    }
    fake = {};
    select(windows, windows.provided, L"one two", 0, 3);
    requireOk(replace(targetFor(windows, windows.provided), upper, {}, {focused, ignoresControlInsert, paste}));
    require(readEdit(windows.hidden) == L"1 two", "Ctrl+C in a known text field");
    require(clipboardText() == L"original", "Clipboard after Ctrl+C");
}

void registeredFormats(Windows windows) {
    const auto custom = RegisterClipboardFormatW(L"MultiTool.Platform.Test.Private");
    constexpr char data[] = "fixture format";
    constexpr wchar_t text[] = L"original";
    {
        const ClipboardLock lock(windows.foreign);
        require(EmptyClipboard() != FALSE, "Empty clipboard");
        setFormat(CF_UNICODETEXT, text, sizeof(text));
        setFormat(custom, data, sizeof(data));
    }
    select(windows, windows.edit, L"hello", 0, 5);
    requireOk(run(windows, windows.edit, [](std::string) { return "new"; }));
    const ClipboardLock lock(nullptr);
    require(sameFormat(custom, data, sizeof(data)), "Registered format was lost");
}

void lastWordStaysPrivate(Windows windows) {
    for (const auto field : {windows.edit, windows.rich}) {
        seed(windows.foreign, L"original");
        select(windows, field, L"first ghbdtn", 12, 12);
        const auto copies = presses(InputChord::Copy) + presses(InputChord::CopyFallback);
        const auto first = run(windows, field, toRussian, true);
        requireOk(first);
        requireOk(run(windows, field, toRussian, true));
        require(presses(InputChord::Copy) + presses(InputChord::CopyFallback) == copies,
            "The last word went through the clipboard");
    }
}

void caretStaysWithoutWord(Windows windows) {
    struct Sample { const wchar_t* text; int caret; };
    for (const auto field : {windows.lines, windows.rich}) {
        for (const auto [text, caret] : {Sample{L"ghbdtn", 0}, Sample{L"ghbdtn\tvbh", 7}, Sample{L"   ", 3}}) {
            seed(windows.foreign, L"original");
            select(windows, field, text, caret, caret);
            const auto before = allPresses();
            const auto sequence = GetClipboardSequenceNumber();
            nothingPressed(run(windows, field, toRussian, true), "error.platform.no_selection", before, sequence,
                "No word at the caret");
            require(SendMessageW(field, EM_GETSEL, 0, 0) == MAKELONG(caret, caret), "Caret moved");
        }
    }
    select(windows, windows.opaque, L"ghbdtn", 0, 0);
    const auto result = run(windows, windows.opaque, toRussian, true);
    require(!result.ok && result.errorKey == "error.platform.no_selection", "No word through the clipboard");
    require(SendMessageW(windows.hidden, EM_GETSEL, 0, 0) == 0, "Caret moved in a field read through the clipboard");
}

void punctuationThroughClipboard(Windows windows) {
    for (const auto text : {L"first hf,jnf", L"hf,jnf"}) {
        seed(windows.foreign, L"original");
        const auto size = static_cast<int>(wcslen(text));
        select(windows, windows.opaque, text, size, size);
        std::string taken;
        requireOk(run(windows, windows.opaque, [&](std::string word) -> std::optional<std::string> {
            taken = std::move(word);
            return "работа";
        }, true));
        if (taken != "hf,jnf") throw std::runtime_error("Word through the clipboard: '" + taken + "'");
        require(readEdit(windows.hidden) == std::wstring(text, text + size - 6) + L"работа", "Word replacement");
        require(clipboardText() == L"original", "Clipboard after reading a word");
    }
}

void punctuationStopsTheSelection(Windows windows) {
    stopsAtPunctuation = true;
    struct Restore { ~Restore() { stopsAtPunctuation = false; } } restore;
    punctuationThroughClipboard(windows);
}

void realLayoutFix(Windows windows) {
    const std::pair<const wchar_t*, const wchar_t*> samples[]{
        {L"first hf,jnf", L"first работа"}, {L"first ghbdtn!", L"first привет!"}, {L"first j,]trn", L"first объект"}};
    for (const auto field : {windows.edit, windows.rich, windows.opaque}) {
        for (const auto& [typed, expected] : samples) {
            const auto size = static_cast<int>(wcslen(typed));
            seed(windows.foreign, L"original");
            select(windows, field, typed, size, size);
            requireOk(run(windows, field, [](std::string word) { return fixLayout(word); }, true));
            const auto text = readEdit(field == windows.opaque ? windows.hidden : field);
            if (text != expected) throw std::runtime_error("Converted to '" + wideToUtf8(text).value_or("?") + "'");
        }
    }
}

void insertKeepsQuiet(Windows windows) {
    for (const auto field : {windows.edit, windows.rich, windows.opaque}) {
        seed(windows.foreign, L"plain");
        select(windows, field, L"one two", 0, 3);
        const auto before = allPresses();
        requireOk(replace(targetFor(windows, field), [](std::string) { return "plain"; }, {.insert = true},
            {focused, send, paste}));
        require(allPresses() == before, "Insertion copied or selected something first");
        require(readEdit(field == windows.opaque ? windows.hidden : field) == L"plain two", "Insertion over a selection");
        require(clipboardText() == L"plain", "Clipboard after an insertion");
    }
}

void objectsAreKept(Windows windows) {
    constexpr char table[] = "{\\rtf1\\ansi before\\par\\trowd\\cellx2000\\pard\\intbl cell\\cell\\row\\pard after\\par}";
    SETTEXTEX options{ST_DEFAULT, CP_ACP};
    seed(windows.foreign, L"original");
    select(windows, windows.rich, L"", 0, 0);
    SendMessageW(windows.rich, EM_SETTEXTEX, reinterpret_cast<WPARAM>(&options), reinterpret_cast<LPARAM>(table));
    SendMessageW(windows.rich, EM_SETSEL, 0, -1);
    const auto kept = readEdit(windows.rich);
    const auto rich = run(windows, windows.rich, [](std::string) { return "TEXT"; });
    require(!rich.ok && rich.errorKey == "error.platform.objects" && rich.text == "TEXT", "Selected table was not refused");
    require(readEdit(windows.rich) == kept, "Selected table changed");
    select(windows, windows.opaque, L"hello", 0, 5);
    const auto copied = replace(targetFor(windows, windows.opaque), [](std::string) { return "HELLO"; }, {},
        {focused, [](FocusTarget target, InputChord chord, unsigned count, ULONG_PTR tag) {
            if (!send(target, chord, count, tag)) return false;
            constexpr char html[] = "<!--StartFragment--><p>hello<img src=\"a.png\"></p><!--EndFragment-->";
            const ClipboardLock lock(target.window);
            setFormat(RegisterClipboardFormatW(L"HTML Format"), html, sizeof(html));
            return true;
        }, paste});
    require(!copied.ok && copied.errorKey == "error.platform.objects" && copied.text == "HELLO", "Copied picture");
    require(readEdit(windows.hidden) == L"hello" && clipboardText() == L"original", "Copied picture was destroyed");
}

void busyClipboardRestore(Windows windows) {
    static std::jthread holder;
    seed(windows.foreign, L"original");
    select(windows, windows.edit, L"hello", 0, 5);
    requireOk(replace(targetFor(windows, windows.edit), [](std::string) { return "new"; }, {},
        {focused, send, [](FocusTarget target, HWND owner, ULONG_PTR tag, Deadline deadline) {
            if (!paste(target, owner, tag, deadline)) return false;
            std::promise<void> held;
            auto ready = held.get_future();
            holder = std::jthread([held = std::move(held)]() mutable {
                while (!OpenClipboard(nullptr)) Sleep(1);
                held.set_value();
                Sleep(2500);
                CloseClipboard();
            });
            ready.wait();
            return true;
        }}));
    require(clipboardText() == L"original", "Clipboard held by another program was not restored");
}

void failuresStillRestore(Windows windows) {
    seed(windows.foreign, L"original");
    select(windows, windows.opaque, L"hello", 0, 5);
    const auto copied = replace(targetFor(windows, windows.opaque), [](std::string) { return "new"; }, {},
        {[](FocusTarget target) {
            if (clipboardOwnerProcess() && GetClipboardOwner() == target.window) throw std::bad_alloc();
            return focused(target);
        }, [](FocusTarget target, InputChord chord, unsigned count, ULONG_PTR tag) {
            if (!send(target, chord, count, tag)) return false;
            seed(target.window, L"hello");
            return true;
        }, paste});
    require(!copied.ok && copied.errorKey == "error.platform.unexpected", "Exception was not reported");
    require(clipboardText() == L"original", "Exception after a copy lost the clipboard");
    select(windows, windows.edit, L"hello", 0, 5);
    const auto pasted = replace(targetFor(windows, windows.edit), [](std::string) { return "new"; }, {},
        {focused, send, [](FocusTarget target, HWND, ULONG_PTR, Deadline) -> bool {
            PostMessageW(target.window, latePaste, 0, 0);
            throw std::bad_alloc();
        }});
    require(!pasted.ok && pasted.errorKey == "error.platform.unexpected", "Exception while pasting was not reported");
    require(readEdit(windows.edit) == L"new", "Exception while pasting inserted the previous clipboard");
    require(clipboardText() == L"original", "Exception while pasting lost the clipboard");
}

void largeText(Windows windows) {
    SendMessageW(windows.lines, EM_SETLIMITTEXT, 0, 0);
    std::wstring text(static_cast<std::size_t>(textLimit) + 1, L'a');
    for (std::size_t index = 28; index < text.size() - 2; index += 30) {
        text[index] = L'\r';
        text[index + 1] = L'\n';
    }
    const auto prepared = Clock::now();
    seed(windows.foreign, L"original");
    select(windows, windows.lines, text.c_str(), 0, -1);
    const auto before = allPresses();
    const auto sequence = GetClipboardSequenceNumber();
    nothingPressed(run(windows, windows.lines, [](std::string) { return "b"; }), "error.platform.too_large", before,
        sequence, "Text above the limit");
    text.pop_back();
    select(windows, windows.lines, text.c_str(), 0, -1);
    const auto started = Clock::now();
    std::cout << "TIME preparing the large field: "
        << std::chrono::duration_cast<std::chrono::milliseconds>(started - prepared).count() << " ms" << std::endl;
    const auto result = run(windows, windows.lines, [](std::string source) {
        std::ranges::replace(source, 'a', 'b');
        return source;
    });
    std::cout << "TIME text at the limit: "
        << std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - started).count() << " ms\n";
    requireOk(result);
    require(SendMessageW(windows.lines, WM_GETTEXTLENGTH, 0, 0) == textLimit, "Large replacement size");
    require(clipboardText() == L"original", "Clipboard after a large text");
    select(windows, windows.lines, L"", 0, 0);
    SendMessageW(windows.rich, EM_EXLIMITTEXT, 0, textLimit);
    select(windows, windows.rich, text.c_str(), 0, -1);
    const auto reading = Clock::now();
    const auto rich = inspectSelection(targetFor(windows, windows.rich), reading + 10s);
    std::cout << "TIME reading " << rich.text.size() << " bytes through UI Automation: "
        << std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - reading).count() << " ms\n";
    select(windows, windows.rich, L"", 0, 0);
}

void undoRequestsOriginalLayout(Windows windows) {
    seed(windows.foreign, L"original");
    select(windows, windows.edit, L"first ghbdtn", 12, 12);
    const auto original = GetKeyboardLayout(targetFor(windows, windows.edit).thread);
    const auto first = run(windows, windows.edit, toRussian, true);
    requireOk(first);
    SetWindowLongPtrW(windows.edit, GWLP_USERDATA, 0);
    const auto second = run(windows, windows.edit, toRussian, true);
    requireOk(second);
    require(second.undone, "Correction was not undone");
    require(SendMessageW(windows.edit, receivedLayout, 0, 0) == reinterpret_cast<LRESULT>(original),
        "Undo did not ask for the original layout");
    const auto variant = reinterpret_cast<HKL>(reinterpret_cast<UINT_PTR>(original) ^ 0x10000);
    const auto language = PRIMARYLANGID(LOWORD(reinterpret_cast<UINT_PTR>(original)));
    if (language == LANG_ENGLISH) require(layoutForText(L"text", variant) == variant, "Another English layout was chosen");
    if (language == LANG_RUSSIAN) require(layoutForText(L"текст", variant) == variant, "Another Russian layout was chosen");
}

void spreadsheetCell(Windows) {
    registerClass(L"XLMAIN", DefWindowProcW);
    registerClass(L"EXCEL7", DefWindowProcW);
    const auto instance = GetModuleHandleW(nullptr);
    const auto frame = CreateWindowW(L"XLMAIN", nullptr, WS_OVERLAPPEDWINDOW, 0, 0, 10, 10, nullptr, nullptr, instance, nullptr);
    const auto grid = CreateWindowW(L"EXCEL7", nullptr, WS_CHILD, 0, 0, 10, 10, frame, nullptr, instance, nullptr);
    const FocusTarget target{frame, grid, GetCurrentThreadId(), GetCurrentProcessId()};
    const auto result = replace(target, toRussian, {.layoutFix = true}, {alwaysFocused, acceptedChord, acceptedPaste});
    DestroyWindow(frame);
    require(!result.ok && result.errorKey == "error.platform.cells", "Layout fix in a selected spreadsheet cell");
}

void postLater(HWND window, UINT message, WPARAM first, LPARAM second, DWORD delay) {
    std::thread([=] {
        Sleep(delay);
        PostMessageW(window, message, first, second);
    }).detach();
}

void stalledPagePastesLate(Windows windows) {
    const auto field = windows.browser;
    seed(windows.foreign, L"PRIVATE");
    select(windows, field, L"hello", 0, 5);
    const auto result = replace(targetFor(windows, field), [](std::string) { return "new"; }, {},
        {focused, send, [](FocusTarget target, HWND, ULONG_PTR, Deadline) {
            postLater(target.window, latePaste, 0, 0, 7000);
            return true;
        }});
    Sleep(200);
    requireOk(result);
    require(readEdit(windows.hidden) == L"new", "A stalled page pasted the previous clipboard");
    require(clipboardText() == L"PRIVATE", "Clipboard after a stalled page pasted");
}

void pageThatNeverPastesKeepsOurText(Windows windows) {
    const auto field = windows.browser;
    seed(windows.foreign, L"PRIVATE");
    select(windows, field, L"hello", 0, 5);
    const auto result = replace(targetFor(windows, field), [](std::string) { return "new"; }, {.patience = 1000ms},
        {focused, send, [](FocusTarget, HWND, ULONG_PTR, Deadline) { return true; }});
    require(!result.ok && result.errorKey == "error.platform.paste_pending", "Unproven paste in a browser");
    require(clipboardText() == L"new", "The previous clipboard came back before the page pasted");
}

std::atomic<int> browserCopies = 0;

void stalledPageCopiesLate(Windows windows) {
    const auto field = windows.browser;
    seed(windows.foreign, L"original");
    select(windows, field, L"hello", 0, 5);
    const auto result = replace(targetFor(windows, field), [](std::string) { return "new"; }, {},
        {focused, [](FocusTarget, InputChord, unsigned, ULONG_PTR) { return true; }, paste});
    require(!result.ok, "Copy without an answer");
    Sleep(1500);
    const auto sequence = GetClipboardSequenceNumber();
    require(SendMessageW(windows.frame, editCommand, static_cast<WPARAM>(InputChord::Copy), 1) != FALSE, "Late copy");
    Sleep(500);
    require(GetClipboardSequenceNumber() != sequence, "The late copy never happened");
    require(clipboardText() == L"original", "A stalled page replaced the original clipboard");
}

std::atomic<UserInput> userKeys = UserInput::None;

void copyDuringTheWatch(Windows windows, UserInput input, DWORD held, DWORD delay, std::wstring_view expected) {
    seed(windows.foreign, L"original");
    select(windows, windows.browser, L"hello", 0, 5);
    userKeys = UserInput::None;
    const auto result = replace(targetFor(windows, windows.browser), [](std::string) { return "new"; }, {},
        {focused, [](FocusTarget, InputChord, unsigned, ULONG_PTR) { return true; }, paste,
            [](FocusTarget) { return userKeys.load(); }});
    require(!result.ok && result.cleanup.joinable(), "No watch for a late copy");
    Sleep(500);
    userKeys = input;
    Sleep(held);
    userKeys = UserInput::None;
    Sleep(delay);
    require(SendMessageW(windows.frame, editCommand, static_cast<WPARAM>(InputChord::Copy), 1) != FALSE, "Copy");
    Sleep(700);
    require(clipboardText() == expected, "Wrong clipboard after a copy during the watch");
}

void ownCopyInTheStalledPageStays(Windows windows) {
    copyDuringTheWatch(windows, UserInput::Copy, 50, 2000, L"hello");
    copyDuringTheWatch(windows, UserInput::Other, 50, 300, L"hello");
}

void clickDoesNotEndTheWatch(Windows windows) {
    copyDuringTheWatch(windows, UserInput::Other, 50, 1500, L"original");
}

void probeCopyLandsBeforeTheNextCopy(Windows windows) {
    seed(windows.foreign, L"original");
    select(windows, windows.opaque, L"first ghbdtn", 12, 12);
    browserCopies = 0;
    const auto result = replace(targetFor(windows, windows.opaque), toRussian, {.layoutFix = true},
        {focused, [](FocusTarget target, InputChord chord, unsigned count, ULONG_PTR tag) {
            if (chord == InputChord::Copy && !browserCopies++) return true;
            if (!send(target, chord, count, tag)) return false;
            return chord != InputChord::LastWord || browserCopies > 1 || send(target, InputChord::Copy, 1, tag);
        }, paste});
    Sleep(300);
    std::cout << "NOTE probe copy landed late: key=" << result.errorKey << '\n';
    require(clipboardText() == L"original", "A late probe copy replaced the original clipboard");
}

void secondActionWaitsForTheFirst(Windows windows) {
    wchar_t station[256]{};
    require(GetUserObjectInformationW(GetProcessWindowStation(), UOI_NAME, station, sizeof(station), nullptr) != FALSE,
        "Window station name");
    const auto name = L"Local\\MultiTool.Platform.Replace.v1." + std::wstring(station);
    seed(windows.foreign, L"original");
    select(windows, windows.opaque, L"hello", 0, 5);
    std::promise<void> held;
    auto ready = held.get_future();
    std::atomic<bool> done = false;
    std::jthread owner([&] {
        const WinHandle mutex(CreateMutexW(nullptr, TRUE, name.c_str()));
        held.set_value();
        while (!done) Sleep(5);
        if (mutex) ReleaseMutex(mutex.get());
    });
    ready.wait();
    const auto before = allPresses();
    const auto sequence = GetClipboardSequenceNumber();
    const auto result = run(windows, windows.opaque, [](std::string) { return "new"; });
    done = true;
    owner.join();
    nothingPressed(result, "error.platform.busy", before, sequence, "Action while another one holds the lock");
    require(readEdit(windows.hidden) == L"hello", "Action while another one holds the lock changed the field");
}

void cutMarkIsNotContent(Windows windows) {
    constexpr DWORD move = 2;
    constexpr char sheet[] = "ID;P\r\nC;Y1;X1;K1\r\nE\r\n";
    {
        const ClipboardLock lock(windows.foreign);
        require(EmptyClipboard() != FALSE, "Empty clipboard before a cut mark");
        setFormat(RegisterClipboardFormatW(L"Preferred DropEffect"), &move, sizeof(move));
        setFormat(CF_SYLK, sheet, sizeof(sheet));
    }
    const auto sequence = GetClipboardSequenceNumber();
    select(windows, windows.edit, L"hello", 0, 5);
    const auto result = run(windows, windows.edit, [](std::string) { return "new"; });
    require(!result.ok && result.errorKey == "error.platform.clipboard_unsupported",
        "A cut mark was taken for content that can be restored");
    require(GetClipboardSequenceNumber() == sequence, "A clipboard that cannot be restored was modified");
    require(readEdit(windows.edit) == L"hello", "A clipboard that cannot be restored was replaced");
}

bool pasteAfterLongStall(FocusTarget target, HWND, ULONG_PTR, Deadline) {
    PostMessageW(target.window, stall, 3000, 0);
    return PostMessageW(target.window, latePaste, 0, 0) != FALSE;
}

void actionDuringWait(Windows local) {
    const Remote remote;
    const auto windows = remote.windows;
    SendMessageW(windows.frame, setFocus, 0, reinterpret_cast<LPARAM>(windows.edit));
    setRemoteText(windows.edit, L"hello", 0, 5);
    seed(local.foreign, L"original");
    ReplaceOutcome waiting;
    std::jthread first([&] {
        waiting = replace(targetFor(windows, windows.edit), [](std::string) { return "new"; }, {},
            {focused, send, pasteAfterLongStall});
    });
    Sleep(500);
    for (const auto field : {local.edit, local.opaque}) {
        select(local, field, L"first ghbdtn", 12, 12);
        const auto started = Clock::now();
        requireOk(run(local, field, toRussian, true));
        require(Clock::now() - started < 2s, "A new action was blocked by a waiting one");
        require(readEdit(field == local.opaque ? local.hidden : field) == L"first привет", "Action during the wait");
    }
    const auto same = replace(targetFor(windows, windows.edit), toRussian, {.budget = 200ms}, {alwaysFocused, send, paste});
    require(!same.ok && same.errorKey == "error.platform.busy", "Second action in the stalled application");
    first.join();
    requireOk(waiting);
    require(readEdit(windows.edit) == L"new", "The waiting action pasted something else");
    require(clipboardText() == L"original", "Clipboard after two overlapping actions");
}

void unresponsiveKeepsText(Windows local) {
    seed(local.foreign, L"PRIVATE");
    const Remote remote;
    const auto windows = remote.windows;
    SendMessageW(windows.frame, setFocus, 0, reinterpret_cast<LPARAM>(windows.edit));
    setRemoteText(windows.edit, L"hello", 0, 5);
    const auto result = replace(targetFor(windows, windows.edit), [](std::string) { return "new"; }, {.patience = 1000ms},
        {focused, send, pasteAfterLongStall});
    require(!result.ok && result.errorKey == "error.platform.paste_pending" && result.text == "new", "Unproven paste");
    require(clipboardText() == L"new", "The previous clipboard was returned to a hung application");
    SendMessageW(windows.frame, WM_NULL, 0, 0);
    Sleep(300);
    require(readEdit(windows.edit) == L"new", "Late paste after the wait ended");
}

void closedApplicationRestores(Windows local) {
    static HANDLE victim = nullptr;
    const Remote remote;
    const auto windows = remote.windows;
    seed(local.foreign, L"original");
    SendMessageW(windows.frame, setFocus, 0, reinterpret_cast<LPARAM>(windows.edit));
    setRemoteText(windows.edit, L"hello", 0, 5);
    victim = remote.process.handle();
    const auto started = Clock::now();
    const auto result = replace(targetFor(windows, windows.edit), [](std::string) { return "new"; }, {},
        {alwaysFocused, send, [](FocusTarget, HWND, ULONG_PTR, Deadline) { return TerminateProcess(victim, 1) != FALSE; }});
    require(!result.ok && result.text == "new" && Clock::now() - started < 5s, "Application closed before the paste");
    require(clipboardText() == L"original", "Clipboard after the application was closed");
}

void userCopyDuringLateCopyWait(Windows local) {
    const Remote remote;
    const auto windows = remote.windows;
    seed(local.foreign, L"original");
    SendMessageW(windows.frame, setFocus, 0, reinterpret_cast<LPARAM>(windows.opaque));
    setRemoteText(windows.hidden, L"hello", 0, 5);
    auto result = replace(targetFor(windows, windows.opaque), [](std::string) { return "new"; }, {},
        {alwaysFocused, [](FocusTarget target, InputChord, unsigned, ULONG_PTR) {
            return PostMessageW(target.window, stall, 1500, 0) != FALSE;
        }, paste});
    require(!result.ok && result.cleanup.joinable(), "No watch for a late copy");
    seed(local.foreign, L"copied by the user");
    waitForCleanup(result);
    require(clipboardText() == L"copied by the user", "The watch replaced a copy made by the user");
}

bool pasteAfterManagerRead(FocusTarget target, HWND, ULONG_PTR, Deadline) {
    std::thread([target] {
        clipboardText();
        PostMessageW(target.window, latePaste, 0, 0);
    }).detach();
    return true;
}

void slowPasteAfterManager(Windows windows) {
    for (const auto field : {windows.edit, windows.rich}) {
        seed(windows.foreign, L"PRIVATE");
        select(windows, field, L"hello", 0, 5);
        requireOk(replace(targetFor(windows, field), [](std::string) { return "new"; }, {},
            {focused, send, [](FocusTarget target, HWND, ULONG_PTR, Deadline) {
                std::thread([target] {
                    clipboardText();
                    Sleep(1200);
                    PostMessageW(target.window, latePaste, 0, 0);
                }).detach();
                return true;
            }}));
        require(readEdit(field) == L"new" && clipboardText() == L"PRIVATE", "Slow paste after a manager read");
    }
}

void underLoad(Windows windows) {
    std::atomic<bool> stop = false;
    std::vector<std::jthread> burners;
    for (unsigned index = 0; index < std::thread::hardware_concurrency(); ++index) {
        burners.emplace_back([&] { while (!stop) YieldProcessor(); });
    }
    const struct StopBurners {
        std::atomic<bool>& stop;
        ~StopBurners() { stop = true; }
    } guard{stop};
    int completed = 0, total = 0;
    std::vector<std::string> refusals;
    const auto attempt = [&](HWND field, const wchar_t* text, int start, int end, bool layout,
        bool (*pasting)(FocusTarget, HWND, ULONG_PTR, Deadline), std::wstring_view expected) {
        seed(windows.foreign, L"PRIVATE");
        select(windows, field, text, start, end);
        auto result = replace(targetFor(windows, field), toRussian, {.layoutFix = layout}, {focused, send, pasting});
        waitForCleanup(result);
        const auto content = readEdit(field == windows.opaque ? windows.hidden : field);
        if (content != text && content != expected) {
            throw std::runtime_error("Load: the field holds '" + wideToUtf8(content).value_or("?") + "' instead of '" +
                wideToUtf8(expected).value_or("?") + "', outcome '" + result.errorKey + "', field " +
                std::to_string(GetDlgCtrlID(field)));
        }
        require(result.ok == (content == expected), "Load: the outcome does not match the field");
        const auto clipboard = clipboardText();
        if (clipboard != L"PRIVATE") {
            throw std::runtime_error("Load: the clipboard holds '" + wideToUtf8(clipboard).value_or("?") + "'");
        }
        completed += result.ok;
        ++total;
        if (!result.ok) refusals.push_back(result.errorKey);
    };
    for (int round = 0; round < 12; ++round) {
        for (const auto field : {windows.edit, windows.rich, windows.opaque}) {
            attempt(field, L"first ghbdtn", 12, 12, true, paste, L"first привет");
            attempt(field, L"ghbdtn", 0, 6, false, pasteAfterManagerRead, L"привет");
        }
        attempt(windows.edit, L"vbh", 0, 3, false, [](FocusTarget target, HWND, ULONG_PTR, Deadline) {
            PostMessageW(target.window, stall, 300, 0);
            return PostMessageW(target.window, latePaste, 0, 0) != FALSE;
        }, L"мир");
    }
    std::cout << "NOTE under load: " << completed << " of " << total << " completed, refused:";
    for (const auto& key : refusals) std::cout << ' ' << key;
    std::cout << '\n';
    require(completed * 10 >= total * 8, "Load: too many refusals");
}

constexpr wchar_t desktopPrefix[] = L"MultiTool";
constexpr DWORD stationWait = 240000;

BOOL CALLBACK countRun(wchar_t* name, LPARAM count) {
    if (std::wstring_view(name).starts_with(desktopPrefix)) ++*reinterpret_cast<int*>(count);
    return TRUE;
}

int runsOn(HWINSTA station) {
    int count = 0;
    EnumDesktopsW(station, countRun, reinterpret_cast<LPARAM>(&count));
    return count;
}

void waitForOtherRuns(HWINSTA station) {
    const auto deadline = GetTickCount64() + stationWait;
    while (runsOn(station) && GetTickCount64() < deadline) Sleep(200);
}

int runScenarios() {
    const WindowFixture fixture;
    if (!fixture.handles.frame || !focused(targetFor(fixture.handles, fixture.handles.edit))) {
        std::cout << "SKIPPED: cannot create and focus an EDIT on the isolated desktop\n";
        return 77;
    }
    const std::pair<const char*, void (*)(Windows)> cases[]{
        {"selection and clipboard formats", supportedFormats}, {"last word and immediate undo", lastWordAndUndo},
        {"moved caret is not undone", movedCaretIsNotUndone}, {"typing after a correction", typingAfterCorrection},
        {"undo of several lines", multilineUndo}, {"password field", password},
        {"private-only clipboard", privateOnly}, {"foreign clipboard change", foreignCopy},
        {"focus change", focusChange}, {"foreign copy after paste", copyAfterPaste},
        {"application can refuse layout request", layoutNotification}, {"selection reading", automationSelection},
        {"rich edit layout and undo", richEditLayout}, {"context text", contextText},
        {"control without automation", hiddenSelection}, {"line copied without selection", wholeLineCopy},
        {"clipboard manager reads first", clipboardManager}, {"lagging application", laggingApplication}, {"delayed clipboard formats", delayedOriginal},
        {"cut files stay cut", fileCutSurvives}, {"another process", anotherProcess},
        {"hung application", hungApplication}, {"slow clipboard owner", slowClipboardOwner},
        {"element ownership", elementOwnership}, {"terminals", terminals},
        {"paste deadline and clipboard restore", pasteDeadline}, {"layout correction time", layoutTiming},
        {"review: virtual files on the clipboard", virtualFilesAreNotSacrificed},
        {"review: file copied in Explorer", explorerFileCopy},
        {"review: late paste after giving up", latePasteMustNotInsertOldClipboard},
        {"review: focus lost after the paste key", focusLostAfterPasteKey},
        {"review: late copy after giving up", lateCopyMustNotReplaceClipboard},
        {"review: word typed with punctuation keys", wordWithPunctuationKeys},
        {"review: read-only text", readOnlyStillGivesResult},
        {"review: plain paste at the caret", plainPasteAtCaret},
        {"review: handles over 200 corrections", handleLeaks},
        {"unidentified field is not selected or copied", unidentifiedField},
        {"terminals, lists and several selections", automationRefusals},
        {"Ctrl+C only in known text fields", controlCOnlyInTextFields},
        {"registered formats are restored", registeredFormats},
        {"last word does not reach the clipboard", lastWordStaysPrivate},
        {"caret stays when there is no word", caretStaysWithoutWord},
        {"word with punctuation through the clipboard", punctuationThroughClipboard},
        {"word selected in parts through the clipboard", punctuationStopsTheSelection},
        {"words typed with punctuation keys are converted", realLayoutFix},
        {"insertion does not copy", insertKeepsQuiet}, {"tables and pictures are kept", objectsAreKept},
        {"clipboard busy for 2.5 s before the restore", busyClipboardRestore},
        {"exceptions still restore", failuresStillRestore}, {"text size limit", largeText},
        {"undo asks for the original layout", undoRequestsOriginalLayout}, {"spreadsheet cell", spreadsheetCell},
        {"browser: stalled page pastes late", stalledPagePastesLate},
        {"browser: page never pastes", pageThatNeverPastesKeepsOurText},
        {"browser: stalled page copies late", stalledPageCopiesLate},
        {"browser: own copy in a stalled page stays", ownCopyInTheStalledPageStays},
        {"browser: a click does not end the copy watch", clickDoesNotEndTheWatch},
        {"browser: probe copy lands before the next copy", probeCopyLandsBeforeTheNextCopy},
        {"second action waits for the first", secondActionWaitsForTheFirst},
        {"cut mark alone is not content", cutMarkIsNotContent},
        {"new action while another waits", actionDuringWait},
        {"unresponsive application keeps our text", unresponsiveKeepsText},
        {"closed application", closedApplicationRestores},
        {"user copy during the late copy watch", userCopyDuringLateCopyWait}, {"slow paste after a clipboard manager", slowPasteAfterManager},
        {"processor load", underLoad}
    };
    char filter[128]{};
    GetEnvironmentVariableA("MULTITOOL_TEST_FILTER", filter, sizeof(filter));
    std::size_t passed = 0, chosen = 0;
    for (const auto& [name, test] : cases) {
        if (!(std::string_view(name).find(filter) != std::string_view::npos)) continue;
        ++chosen;
        try {
            test(fixture.handles);
            ++passed;
            std::cout << "PASS " << name << std::endl;
        } catch (const std::exception& failure) {
            std::cout << "FAIL " << name << ": " << failure.what() << std::endl;
            if (runsOn(GetProcessWindowStation()) > 1) {
                std::cout << "NOTE another test run is using the same window station and clipboard" << std::endl;
            }
        }
    }
    std::cout << passed << '/' << chosen << " window scenarios passed" << std::endl;
    return chosen && passed == chosen ? 0 : 1;
}

int runIsolated() {
    const HWINSTA original = GetProcessWindowStation();
    const HWINSTA station = CreateWindowStationW(nullptr, 0, WINSTA_ALL_ACCESS, nullptr);
    HDESK desktop = nullptr;
    const auto desktopName = L"MultiToolPlatformTests" + std::to_wstring(GetCurrentProcessId());
    const WinHandle turn(CreateMutexW(nullptr, FALSE, L"Local\\MultiTool.Platform.Tests"));
    WaitForSingleObject(turn.get(), stationWait);
    if (station && SetProcessWindowStation(station)) {
        waitForOtherRuns(station);
        desktop = CreateDesktopW(desktopName.c_str(), nullptr, nullptr, 0, GENERIC_ALL, nullptr);
        SetProcessWindowStation(original);
    }
    if (!desktop) {
        std::cout << "SKIPPED: isolated Windows desktop unavailable (Win32 " << GetLastError() << ")\n";
        return 77;
    }
    wchar_t name[128]{};
    GetUserObjectInformationW(station, UOI_NAME, name, sizeof(name), nullptr);
    auto path = std::wstring(name) + L"\\" + desktopName;
    const int code = ChildProcess(L"--isolated", path.data()).wait(290000);
    CloseDesktop(desktop);
    CloseWindowStation(station);
    ReleaseMutex(turn.get());
    return code;
}

}

int wmain(int count, wchar_t** arguments) {
    const std::wstring_view role = count > 1 ? arguments[1] : L"";
    if (role == L"--host") return hostRemoteWindow(count > 2 ? std::wcstoul(arguments[2], nullptr, 10) : 0);
    return role == L"--isolated" ? runScenarios() : runIsolated();
}
