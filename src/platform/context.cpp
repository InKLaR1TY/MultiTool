#include "platform_internal.h"
#include "shared/strings.h"

#include <objbase.h>
#include <exdisp.h>
#include <servprov.h>
#include <shlguid.h>
#include <shobjidl.h>
#include <uiautomation.h>
#include <wrl/client.h>

#include <algorithm>
#include <cwctype>

namespace mt {
namespace {

using Microsoft::WRL::ComPtr;
using namespace platform;

class ComApartment {
public:
    explicit ComApartment(DWORD kind) : result_(CoInitializeEx(nullptr, kind)) {}
    ~ComApartment() { if (SUCCEEDED(result_)) CoUninitialize(); }
    explicit operator bool() const { return SUCCEEDED(result_); }

private:
    HRESULT result_;
};

bool hasClass(HWND window, std::wstring_view expected) {
    wchar_t name[64]{};
    const int length = GetClassNameW(window, name, static_cast<int>(std::size(name)));
    return equalsIgnoreCase(std::wstring_view(name, static_cast<std::size_t>(length)), expected);
}

DWORD integrity(HANDLE process) {
    HANDLE rawToken = nullptr;
    if (!OpenProcessToken(process, TOKEN_QUERY, &rawToken)) return 0;
    const WinHandle token(rawToken);
    DWORD size = 0;
    GetTokenInformation(token.get(), TokenIntegrityLevel, nullptr, 0, &size);
    std::vector<std::byte> buffer(size);
    if (!size || !GetTokenInformation(token.get(), TokenIntegrityLevel, buffer.data(), size, &size)) return 0;
    const auto sid = reinterpret_cast<const TOKEN_MANDATORY_LABEL*>(buffer.data())->Label.Sid;
    const auto count = *GetSidSubAuthorityCount(sid);
    return count ? *GetSidSubAuthority(sid, count - 1U) : 0;
}

ComPtr<IShellView> shellView(IDispatch* dispatch) {
    ComPtr<IServiceProvider> services;
    ComPtr<IShellBrowser> browser;
    ComPtr<IShellView> view;
    if (SUCCEEDED(dispatch->QueryInterface(IID_PPV_ARGS(&services))) &&
        SUCCEEDED(services->QueryService(SID_STopLevelBrowser, IID_PPV_ARGS(&browser)))) {
        const auto result = browser->QueryActiveShellView(&view);
        if (FAILED(result)) view.Reset();
    }
    return view;
}

BOOL CALLBACK findVisibleTab(HWND child, LPARAM parameter) {
    if (hasClass(child, L"ShellTabWindowClass") && IsWindowVisible(child)) {
        *reinterpret_cast<HWND*>(parameter) = child;
        return FALSE;
    }
    return TRUE;
}

bool shellDesktop(HWND window) {
    return (hasClass(window, L"Progman") || hasClass(window, L"WorkerW")) &&
        (window == GetShellWindow() || FindWindowExW(window, nullptr, L"SHELLDLL_DefView", nullptr));
}

ComPtr<IShellView> activeFolderView(IShellWindows* windows, HWND root, HWND underCursor, Deadline deadline) {
    if (shellDesktop(root)) {
        VARIANT empty{};
        long desktop = 0;
        ComPtr<IDispatch> dispatch;
        if (SUCCEEDED(windows->FindWindowSW(&empty, &empty, SWC_DESKTOP, &desktop, SWFO_NEEDDISPATCH, &dispatch)) &&
            dispatch) return shellView(dispatch.Get());
        return {};
    }

    HWND tab = nullptr;
    for (HWND child = underCursor; child && child != root && IsChild(root, child); child = GetParent(child)) {
        if (hasClass(child, L"ShellTabWindowClass") && IsWindowVisible(child)) {
            tab = child;
            break;
        }
    }
    if (!tab) EnumChildWindows(root, findVisibleTab, reinterpret_cast<LPARAM>(&tab));
    long count = 0;
    if (FAILED(windows->get_Count(&count))) return {};
    for (long index = 0; index < count && Clock::now() < deadline; ++index) {
        VARIANT item{};
        item.vt = VT_I4;
        item.lVal = index;
        ComPtr<IDispatch> dispatch;
        ComPtr<IWebBrowser2> browser;
        SHANDLE_PTR frame = 0;
        if (FAILED(windows->Item(item, &dispatch)) || !dispatch || FAILED(dispatch.As(&browser)) ||
            FAILED(browser->get_HWND(&frame)) || GetAncestor(reinterpret_cast<HWND>(frame), GA_ROOT) != root) continue;
        auto view = shellView(dispatch.Get());
        HWND viewWindow = nullptr;
        if (view && SUCCEEDED(view->GetWindow(&viewWindow)) && IsWindowVisible(viewWindow) &&
            (tab ? IsChild(tab, viewWindow) : IsChild(root, viewWindow))) return view;
    }
    return {};
}

struct FolderSelection {
    std::vector<std::wstring> files;
    bool withoutPath = false;
};

FolderSelection explorerSelection(HWND root, HWND underCursor, Deadline deadline) {
    const ComApartment com(COINIT_APARTMENTTHREADED);
    if (!com) return {};
    ComPtr<IShellWindows> windows;
    if (FAILED(CoCreateInstance(CLSID_ShellWindows, nullptr, CLSCTX_LOCAL_SERVER, IID_PPV_ARGS(&windows)))) return {};
    const auto view = activeFolderView(windows.Get(), root, underCursor, deadline);
    ComPtr<IFolderView2> folder;
    ComPtr<IShellItemArray> selection;
    DWORD count = 0;
    if (!view || FAILED(view.As(&folder)) || FAILED(folder->GetSelection(FALSE, &selection)) || !selection ||
        FAILED(selection->GetCount(&count))) return {};
    FolderSelection result;
    for (DWORD index = 0; index < count && Clock::now() < deadline; ++index) {
        ComPtr<IShellItem> item;
        if (FAILED(selection->GetItemAt(index, &item))) continue;
        PWSTR path = nullptr;
        if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)) && path) {
            const std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> owned(path, CoTaskMemFree);
            result.files.emplace_back(owned.get());
        } else {
            result.withoutPath = true;
        }
    }
    HWND viewWindow = nullptr;
    if (FAILED(view->GetWindow(&viewWindow)) || (!shellDesktop(root) && !IsWindowVisible(viewWindow))) return {};
    return result;
}

bool isRichEdit(HWND window) {
    wchar_t name[64]{};
    const int length = GetClassNameW(window, name, static_cast<int>(std::size(name)));
    std::wstring_view rest(name, static_cast<std::size_t>(length));
    constexpr std::wstring_view expected = L"RichEdit";
    for (; rest.size() >= expected.size(); rest.remove_prefix(1)) {
        if (equalsIgnoreCase(rest.substr(0, expected.size()), expected)) return true;
    }
    return false;
}

ComPtr<IUIAutomationElement> focusedElement(IUIAutomation* automation, FocusTarget target) {
    ComPtr<IUIAutomationElement> element;
    if (GetForegroundWindow() == target.window && SUCCEEDED(automation->GetFocusedElement(&element)) && element) {
        int process = 0;
        UIA_HWND native = nullptr;
        if (SUCCEEDED(element->get_CurrentProcessId(&process)) &&
            SUCCEEDED(element->get_CurrentNativeWindowHandle(&native)) &&
            ownsElement(target, static_cast<DWORD>(process), static_cast<HWND>(native))) return element;
    }
    element.Reset();
    if (FAILED(automation->ElementFromHandle(target.focus, &element))) element.Reset();
    return element;
}

void limitAutomationWait(IUIAutomation* automation, Deadline deadline) {
    ComPtr<IUIAutomation2> timed;
    const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - Clock::now()).count();
    if (left <= 0 || FAILED(automation->QueryInterface(IID_PPV_ARGS(&timed)))) return;
    timed->put_ConnectionTimeout(static_cast<DWORD>(left));
    timed->put_TransactionTimeout(static_cast<DWORD>(left));
}

std::vector<int> runtimeId(IUIAutomationElement* element) {
    SAFEARRAY* id = nullptr;
    if (FAILED(element->GetRuntimeId(&id)) || !id) return {};
    const std::unique_ptr<SAFEARRAY, decltype(&SafeArrayDestroy)> owned(id, SafeArrayDestroy);
    long lower = 0, upper = 0;
    if (FAILED(SafeArrayGetLBound(id, 1, &lower)) || FAILED(SafeArrayGetUBound(id, 1, &upper)) ||
        upper < lower || upper - lower >= 64) return {};
    std::vector<int> values;
    for (long index = lower; index <= upper; ++index) {
        int value = 0;
        if (FAILED(SafeArrayGetElement(id, &index, &value))) return {};
        values.push_back(value);
    }
    return values;
}

std::optional<std::wstring> rangeText(IUIAutomationTextRange* range) {
    BSTR raw = nullptr;
    if (FAILED(range->GetText(textLimit + 1, &raw))) return {};
    const std::unique_ptr<wchar_t, decltype(&SysFreeString)> text(raw, SysFreeString);
    const auto length = SysStringLen(raw);
    return raw ? std::wstring(raw, length) : std::wstring{};
}

std::wstring_view tail(std::wstring_view text, int units) {
    text = text.substr(text.size() - (std::min)(text.size(), static_cast<std::size_t>(units)));
    if (!text.empty() && text.front() >= 0xDC00 && text.front() <= 0xDFFF) text.remove_prefix(1);
    return text;
}

void readCaret(IUIAutomationTextRange* range, int preceding, Selection& result) {
    ComPtr<IUIAutomationTextRange> prefix;
    int moved = 0;
    if (FAILED(range->Clone(&prefix)) || !prefix || FAILED(prefix->MoveEndpointByUnit(TextPatternRangeEndpoint_Start,
        TextUnit_Character, -preceding, &moved))) return;
    const auto before = rangeText(prefix.Get());
    if (!before) return;
    result.caret = 0;
    result.preceding = wideToUtf8(tail(*before, preceding)).value_or("");
}

bool holdsObjects(IUIAutomationTextRange* range, std::wstring_view text) {
    if (text.find_first_of(L"\uFFFC\uFFF9\a") != text.npos) return true;
    ComPtr<IUIAutomationElementArray> children;
    int count = 0;
    if (FAILED(range->GetChildren(&children)) || !children || FAILED(children->get_Length(&count))) return false;
    for (int index = 0; index < (std::min)(count, 64); ++index) {
        ComPtr<IUIAutomationElement> child;
        CONTROLTYPEID type = 0;
        if (FAILED(children->GetElement(index, &child)) || !child || FAILED(child->get_CurrentControlType(&type))) continue;
        if (type == UIA_ImageControlTypeId || type == UIA_TableControlTypeId || type == UIA_DataGridControlTypeId) return true;
    }
    return false;
}

ElementKind kindOf(IUIAutomationElement* element) {
    BSTR raw = nullptr;
    if (FAILED(element->get_CurrentClassName(&raw))) return ElementKind::Ordinary;
    const std::unique_ptr<wchar_t, decltype(&SysFreeString)> name(raw, SysFreeString);
    return elementKind({raw ? raw : L"", SysStringLen(raw)});
}

bool insideTerminal(IUIAutomation* automation, IUIAutomationElement* element) {
    ComPtr<IUIAutomationTreeWalker> walker;
    if (FAILED(automation->get_ControlViewWalker(&walker)) || !walker) return false;
    ComPtr<IUIAutomationElement> current = element;
    for (int level = 0; level < 3; ++level) {
        ComPtr<IUIAutomationElement> parent;
        if (FAILED(walker->GetParentElement(current.Get(), &parent)) || !parent) return false;
        if (kindOf(parent.Get()) == ElementKind::Terminal) return true;
        current = std::move(parent);
    }
    return false;
}

bool textControl(CONTROLTYPEID type) {
    return type == UIA_EditControlTypeId || type == UIA_DocumentControlTypeId || type == UIA_ComboBoxControlTypeId ||
        type == UIA_GroupControlTypeId;
}

bool listControl(CONTROLTYPEID type) {
    constexpr std::array types{UIA_ListControlTypeId, UIA_ListItemControlTypeId, UIA_TreeControlTypeId,
        UIA_TreeItemControlTypeId, UIA_DataGridControlTypeId, UIA_DataItemControlTypeId, UIA_HeaderControlTypeId,
        UIA_HeaderItemControlTypeId, UIA_MenuItemControlTypeId};
    return std::ranges::find(types, type) != types.end();
}

Selection readRange(IUIAutomationElement* element, Selection result, bool hidden, int preceding) {
    ComPtr<IUIAutomationTextPattern> pattern;
    ComPtr<IUIAutomationTextRangeArray> ranges;
    ComPtr<IUIAutomationTextRange> range;
    int count = 0;
    if (FAILED(element->GetCurrentPatternAs(UIA_TextPatternId, IID_PPV_ARGS(&pattern))) || !pattern ||
        FAILED(pattern->GetSelection(&ranges)) || !ranges || FAILED(ranges->get_Length(&count)) || count < 1 ||
        FAILED(ranges->GetElement(0, &range)) || !range) return result;
    result.multiple = count > 1;
    if (result.multiple || hidden) return result;
    const auto selected = rangeText(range.Get());
    result.tooLarge = selected && selected->size() > textLimit;
    const auto utf8 = selected && !result.tooLarge ? wideToUtf8(*selected) : std::nullopt;
    if (!utf8) return result;
    result.knownSelection = true;
    result.text = *utf8;
    result.objects = !selected->empty() && holdsObjects(range.Get(), *selected);
    if (preceding > 0 && selected->empty()) readCaret(range.Get(), preceding, result);
    return result;
}

bool browserWindow(HWND window) {
    wchar_t name[64]{};
    const int length = GetClassNameW(window, name, static_cast<int>(std::size(name)));
    const std::wstring_view text(name, static_cast<std::size_t>(length));
    return text.starts_with(L"Chrome_") || text.starts_with(L"Mozilla") || text == L"Internet Explorer_Server";
}

std::optional<Selection> documentSelection(IUIAutomationElement* element) {
    CONTROLTYPEID type = 0;
    if (FAILED(element->get_CurrentControlType(&type)) || type != UIA_DocumentControlTypeId) return {};
    auto found = readRange(element, {}, false, 0);
    if (found.text.empty() && !found.tooLarge) return {};
    found.editable = false;
    found.element = runtimeId(element);
    return found;
}

std::optional<Selection> pageSelection(IUIAutomation* automation, IUIAutomationElement* focused, FocusTarget target,
    Deadline deadline) {
    ComPtr<IUIAutomationTreeWalker> walker;
    if (FAILED(automation->get_ControlViewWalker(&walker)) || !walker) return {};
    ComPtr<IUIAutomationElement> current = focused;
    for (int level = 0; level < 64 && Clock::now() < deadline; ++level) {
        ComPtr<IUIAutomationElement> parent;
        if (FAILED(walker->GetParentElement(current.Get(), &parent)) || !parent) break;
        int process = 0;
        if (FAILED(parent->get_CurrentProcessId(&process)) || static_cast<DWORD>(process) != target.process) break;
        if (auto found = documentSelection(parent.Get())) return found;
        current = std::move(parent);
    }
    if (!browserWindow(target.focus) && !browserWindow(target.window)) return {};
    VARIANT type{};
    type.vt = VT_I4;
    type.lVal = UIA_DocumentControlTypeId;
    ComPtr<IUIAutomationCondition> documents;
    if (FAILED(automation->CreatePropertyCondition(UIA_ControlTypePropertyId, type, &documents))) return {};
    const auto patience = (std::min)(deadline, Clock::now() + 700ms);
    do {
        ComPtr<IUIAutomationElement> root, page;
        if (SUCCEEDED(automation->ElementFromHandle(target.window, &root)) && root &&
            SUCCEEDED(root->FindFirst(TreeScope_Descendants, documents.Get(), &page)) && page) return documentSelection(page.Get());
        Sleep(50);
    } while (Clock::now() < patience);
    return {};
}

Selection automationSelection(FocusTarget target, Deadline deadline, int preceding, bool page) {
    Selection result;
    const ComApartment com(COINIT_MULTITHREADED);
    if (!com) return result;
    ComPtr<IUIAutomation> automation;
    if (FAILED(CoCreateInstance(CLSID_CUIAutomation8, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&automation)))) {
        return result;
    }
    limitAutomationWait(automation.Get(), deadline);
    const auto element = focusedElement(automation.Get(), target);
    if (!element) return result;
    BOOL password = FALSE;
    if (FAILED(element->get_CurrentIsPassword(&password))) return result;
    result.password = password != FALSE;
    if (result.password) return result;
    result.element = runtimeId(element.Get());
    const auto kind = kindOf(element.Get());
    result.terminal = kind == ElementKind::Terminal ||
        (!isRichEdit(target.focus) && insideTerminal(automation.Get(), element.Get()));
    if (result.terminal) return result;
    CONTROLTYPEID type = 0;
    element->get_CurrentControlType(&type);
    result.list = listControl(type);
    ComPtr<IUIAutomationValuePattern> value;
    BOOL readOnly = FALSE;
    const bool writable = SUCCEEDED(element->GetCurrentPatternAs(UIA_ValuePatternId, IID_PPV_ARGS(&value))) && value &&
        SUCCEEDED(value->get_CurrentIsReadOnly(&readOnly)) && !readOnly;
    result.editable = !readOnly;
    result.identified = (writable && textControl(type)) || (!readOnly && type == UIA_EditControlTypeId);

    result = readRange(element.Get(), std::move(result), kind == ElementKind::HiddenSelection, preceding);
    if (result.text.empty() && !result.multiple && !result.tooLarge && (page || (!result.identified && !result.list)))
        if (auto found = pageSelection(automation.Get(), element.Get(), target, deadline)) return std::move(*found);
    return result;
}

bool ask(HWND window, UINT message, WPARAM wParam, LPARAM lParam, Deadline deadline, DWORD_PTR& answer) {
    const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - Clock::now()).count();
    return left > 0 && SendMessageTimeoutW(window, message, wParam, lParam, SMTO_ABORTIFHUNG | SMTO_ERRORONEXIT,
        static_cast<UINT>(left), &answer) != 0;
}

Selection editSelection(FocusTarget target, Deadline deadline, int preceding) {
    Selection result;
    const auto style = GetWindowLongPtrW(target.focus, GWL_STYLE);
    DWORD_PTR answer = 0;
    result.editable = !(style & ES_READONLY);
    result.password = (style & ES_PASSWORD) != 0;
    if (result.password || !ask(target.focus, EM_GETPASSWORDCHAR, 0, 0, deadline, answer)) return result;
    result.password = answer != 0;
    if (result.password) return result;
    DWORD start = 0, end = 0;
    if (!ask(target.focus, EM_GETSEL, reinterpret_cast<WPARAM>(&start), reinterpret_cast<LPARAM>(&end), deadline,
        answer) || end < start) return result;
    result.tooLarge = end - start > static_cast<DWORD>(textLimit);
    if (result.tooLarge) return result;
    std::wstring text;
    if (end > start || preceding > 0) {
        if (!ask(target.focus, WM_GETTEXTLENGTH, 0, 0, deadline, answer) || answer > textLimit) return result;
        text.resize(answer + 1);
        if (!ask(target.focus, WM_GETTEXT, text.size(), reinterpret_cast<LPARAM>(text.data()), deadline, answer) ||
            answer > text.size() || answer < end) return result;
    }
    const auto selected = wideToUtf8(end > start ? std::wstring_view(text).substr(start, end - start) :
        std::wstring_view{});
    if (!selected) return result;
    result.knownSelection = true;
    result.text = *selected;
    if (start == end) {
        result.caret = static_cast<int>(start);
        if (preceding > 0) {
            result.preceding = wideToUtf8(tail(std::wstring_view(text).substr(0, start), preceding)).value_or("");
        }
    }
    return result;
}

bool explorerWindow(HWND root) {
    return shellDesktop(root) || hasClass(root, L"CabinetWClass") || hasClass(root, L"ExploreWClass");
}

bool listWindow(HWND window) {
    constexpr std::array names{L"SysListView32", L"SysTreeView32", L"ListBox", L"ComboLBox", L"DirectUIHWND",
        L"SHELLDLL_DefView", L"UIItemsView"};
    return std::ranges::any_of(names, [=](const wchar_t* name) { return hasClass(window, name); });
}

HWND caretWindow(DWORD thread) {
    GUITHREADINFO info{};
    info.cbSize = sizeof(info);
    return GetGUIThreadInfo(thread, &info) ? info.hwndCaret : nullptr;
}

}

FocusTarget captureFocusTarget(HWND window) {
    const HWND root = GetAncestor(window, GA_ROOT);
    const DWORD thread = GetWindowThreadProcessId(root, nullptr);
    if (!thread) return {};
    GUITHREADINFO info{};
    info.cbSize = sizeof(info);
    if (!GetGUIThreadInfo(thread, &info) || GetAncestor(info.hwndFocus, GA_ROOT) != root) return {};
    DWORD process = 0;
    const DWORD focusThread = GetWindowThreadProcessId(info.hwndFocus, &process);
    return {root, info.hwndFocus, focusThread, process};
}

bool isExcludedProcess(std::wstring_view name, const Json& additional) {
    constexpr std::array exact{L"cmd.exe", L"conhost.exe", L"OpenConsole.exe", L"powershell.exe", L"pwsh.exe", L"wt.exe",
        L"bash.exe", L"wsl.exe", L"Hyper.exe", L"mstsc.exe", L"vmconnect.exe", L"vmplayer.exe", L"vmware.exe",
        L"wfica32.exe", L"CDViewer.exe", L"Windows365.exe"};
    constexpr std::array prefixes{L"WindowsTerminal", L"alacritty", L"wezterm", L"tabby", L"mintty", L"putty", L"kitty",
        L"SecureCRT", L"Xshell", L"MobaXterm", L"msrdc", L"TeamViewer", L"AnyDesk", L"RustDesk", L"VirtualBox",
        L"vmware-", L"ConEmu"};
    if (name.empty()) return false;
    if (std::ranges::any_of(exact, [=](std::wstring_view entry) { return equalsIgnoreCase(entry, name); })) return true;
    if (std::ranges::any_of(prefixes, [=](std::wstring_view entry) {
        return name.size() >= entry.size() && equalsIgnoreCase(entry, name.substr(0, entry.size()));
    })) return true;
    if (!additional.isArray()) return false;
    return std::ranges::any_of(additional.asArray(), [=](const Json& entry) {
        const auto value = utf8ToWide(entry.asString());
        return value && !value->empty() && equalsIgnoreCase(*value, name);
    });
}

ActionContext readContext(HWND window, POINT cursor, std::chrono::milliseconds budget, std::string* errorKey) {
    const HWND underCursor = WindowFromPoint(cursor);
    const HWND root = GetAncestor(window ? window : underCursor, GA_ROOT);
    ActionContext context{};
    context.window = root;
    if (!root || budget <= 0ms) return context;
    const auto deadline = Clock::now() + budget;
    DWORD process = 0;
    GetWindowThreadProcessId(root, &process);
    if (!canAccess(process)) return context;
    if (explorerWindow(root)) {
        auto selected = queryUntil(deadline, [=] { return explorerSelection(root, underCursor, deadline); });
        if (selected && !selected->files.empty()) {
            context.files = std::move(selected->files);
            context.kind = ContextKind::Files;
        } else if (selected && selected->withoutPath && errorKey) {
            *errorKey = "error.platform.no_path";
        }
        return context;
    }
    const auto target = captureFocusTarget(root);
    if (!target || !canAccess(target.process)) return context;
    const auto selection = inspectSelection(target, deadline, 0, true);
    const auto focused = captureFocusTarget(root);
    if (!selection.password && !selection.text.empty() && (!focused || focused == target)) {
        context.kind = ContextKind::Text;
        context.text = selection.text;
    }
    return context;
}

namespace platform {

bool isNativeEdit(HWND window) {
    wchar_t name[64]{};
    const auto length = RealGetWindowClassW(window, name, static_cast<UINT>(std::size(name)));
    return equalsIgnoreCase(std::wstring_view(name, length), L"Edit");
}

bool isTerminalWindow(HWND window) {
    constexpr std::array names{L"ConsoleWindowClass", L"CASCADIA_HOSTING_WINDOW_CLASS", L"PseudoConsoleWindow",
        L"mintty", L"PuTTY", L"KiTTY", L"VirtualConsoleClass", L"org.wezfurlong.wezterm", L"HwndTerminalClass",
        L"TscShellContainerClass"};
    return std::ranges::any_of(names, [=](const wchar_t* name) { return hasClass(window, name); });
}

bool ownsElement(FocusTarget target, DWORD elementProcess, HWND elementWindow) {
    return elementProcess == target.process &&
        (!elementWindow || elementWindow == target.focus || IsChild(target.focus, elementWindow));
}

ElementKind elementKind(std::wstring_view className) {
    const auto contains = [](std::wstring_view text, std::wstring_view part) {
        for (; text.size() >= part.size(); text.remove_prefix(1)) {
            if (equalsIgnoreCase(text.substr(0, part.size()), part)) return true;
        }
        return false;
    };
    for (const auto part : {L"xterm", L"TermControl", L"terminal", L"JediTerm"}) {
        if (contains(className, part)) return ElementKind::Terminal;
    }
    if (contains(className, L"monaco") || contains(className, L"inputarea") ||
        contains(className, L"native-edit-context")) return ElementKind::HiddenSelection;
    return ElementKind::Ordinary;
}

bool canAccess(DWORD process) {
    if (!process) return false;
    if (process == GetCurrentProcessId()) return true;
    const WinHandle target(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, process));
    if (!target) return false;
    const auto level = integrity(target.get());
    static const auto own = integrity(GetCurrentProcess());
    return level && level <= own;
}

std::wstring processName(DWORD process) {
    const WinHandle target(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, process));
    std::wstring path(32768, L'\0');
    auto length = static_cast<DWORD>(path.size());
    if (!target || !QueryFullProcessImageNameW(target.get(), 0, path.data(), &length)) return {};
    path.resize(length);
    const auto slash = path.find_last_of(L"\\/");
    return slash == std::wstring::npos ? path : path.substr(slash + 1);
}

bool isBreak(wchar_t character) {
    return std::iswspace(character) || character == L'\u00A0' || character == L'\uFFFC' || character == L'\a';
}

std::wstring lastWord(std::wstring_view before) {
    auto start = before.size();
    while (start && (before[start - 1] == L' ' || before[start - 1] == L'\u00A0')) --start;
    const auto end = start;
    while (start && !isBreak(before[start - 1])) --start;
    if (start == end || (!start && before.size() >= static_cast<std::size_t>(wordLimit))) return {};
    return std::wstring(before.substr(start));
}

Selection inspectSelection(FocusTarget target, Deadline deadline, int preceding, bool page) {
    Selection result;
    if (isNativeEdit(target.focus)) {
        result = editSelection(target, deadline, preceding);
        result.identified = result.editable;
    } else if (auto found = queryUntil(deadline, [=] { return automationSelection(target, deadline, preceding, page); })) {
        result = std::move(*found);
    }
    const auto caret = caretWindow(target.thread);
    result.caretShown = caret && (caret == target.focus || IsChild(target.focus, caret));
    if (result.identified) return result;
    result.list = result.list || listWindow(target.focus) || explorerWindow(target.window);
    result.cells = hasClass(target.window, L"XLMAIN") && hasClass(target.focus, L"EXCEL7") && !result.caretShown;
    if (result.cells) result.list = false;
    return result;
}

}
}
