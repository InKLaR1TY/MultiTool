#include "window.h"
#include "i18n.h"
#include "page.h"
#include "paths.h"
#include "resource.h"
#include "strings.h"

#include <ole2.h>
#include <WebView2.h>
#include <WebView2EnvironmentOptions.h>
#include <dwmapi.h>
#include <shellscalingapi.h>
#include <wrl.h>

#include <algorithm>

namespace mt::web {
namespace {

using Microsoft::WRL::Callback;
using Microsoft::WRL::ComPtr;

constexpr UINT_PTR closeTimer = 1;
constexpr UINT_PTR processTimer = 2;
constexpr UINT closeLimit = 3000;
constexpr ULONGLONG exitLimit = 5000;
constexpr UINT browserExited = WM_APP + 1;
constexpr UINT browserLost = WM_APP + 2;
constexpr UINT pageFinished = WM_APP + 3;
constexpr UINT pageLost = WM_APP + 4;

using Memory = std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)>;

Memory owned(PWSTR value) { return {value, CoTaskMemFree}; }

std::vector<std::filesystem::path> droppedFiles(ICoreWebView2WebMessageReceivedEventArgs* args) {
    std::vector<std::filesystem::path> files;
    ComPtr<ICoreWebView2WebMessageReceivedEventArgs2> extended;
    ComPtr<ICoreWebView2ObjectCollectionView> objects;
    UINT32 count = 0;
    if (FAILED(args->QueryInterface(IID_PPV_ARGS(&extended))) || FAILED(extended->get_AdditionalObjects(&objects)) ||
        !objects || FAILED(objects->get_Count(&count))) return files;
    for (UINT32 index = 0; index < count; ++index) {
        ComPtr<IUnknown> object;
        ComPtr<ICoreWebView2File> file;
        PWSTR path = nullptr;
        if (FAILED(objects->GetValueAtIndex(index, &object)) || !object || FAILED(object.As(&file)) || FAILED(file->get_Path(&path))) continue;
        if (const auto name = owned(path); name && *name) files.emplace_back(name.get());
    }
    return files;
}

}

std::wstring text(std::string_view key) { return utf8ToWide(tr(key)).value_or(L"MultiTool"); }

void showError(std::string_view titleKey, std::string_view key) {
    MessageBoxW(nullptr, text(key).c_str(), text(titleKey).c_str(), MB_ICONERROR | MB_OK);
}

struct Window::Browser {
    ComPtr<ICoreWebView2Environment> environment;
    ComPtr<ICoreWebView2Controller> controller;
    ComPtr<ICoreWebView2> view;
    WinHandle process;
    UINT id = 0;
    bool initializing = true;
    bool exitEvent = false;
};

Window::Window(WindowOptions options) : options_(std::move(options)), browser_(std::make_unique<Browser>()) {}

Window::~Window() = default;

bool Window::ready() const { return browser_->view != nullptr; }

std::wstring Window::title() const { return text(options_.titleKey); }

bool Window::handle(UINT, WPARAM, LPARAM) { return false; }

void Window::appearance() {
    const auto& root = settings();
    setLanguage(root["language"].asString());
    const auto color = theme().background;
    const COLORREF caption = RGB((color >> 16) & 255, (color >> 8) & 255, color & 255);
    const auto& mode = root["theme"]["mode"].asString();
    DWORD systemLight = 0;
    DWORD size = sizeof(systemLight);
    if (mode == "system") {
        RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
            L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &systemLight, &size);
    }
    const BOOL dark = mode != "purple-light" && !(mode == "system" && systemLight);
    DwmSetWindowAttribute(window_, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark));
    DwmSetWindowAttribute(window_, DWMWA_CAPTION_COLOR, &caption, sizeof(caption));
    SetWindowTextW(window_, title().c_str());
    ComPtr<ICoreWebView2Controller2> colorController;
    if (browser_->controller && SUCCEEDED(browser_->controller.As(&colorController))) {
        colorController->put_DefaultBackgroundColor({255, GetRValue(caption), GetGValue(caption), GetBValue(caption)});
    }
}

void Window::bounds() const {
    RECT area{};
    if (browser_->controller && GetClientRect(window_, &area)) browser_->controller->put_Bounds(area);
}

void Window::post(const Json& data) const {
    if (!browser_->view) return;
    if (const auto body = utf8ToWide(dumpJson(data))) browser_->view->PostWebMessageAsJson(body->c_str());
}

void Window::pageFailed(int kind) {
    if (closing_ || closed_ || (kind != COREWEBVIEW2_PROCESS_FAILED_KIND_RENDER_PROCESS_EXITED &&
        kind != COREWEBVIEW2_PROCESS_FAILED_KIND_RENDER_PROCESS_UNRESPONSIVE)) return;
    reloading();
    if (!std::exchange(reloaded_, true) && SUCCEEDED(browser_->view->Reload())) return;
    PostMessageW(window_, pageLost, 0, 0);
}

void Window::savePlacement() const {
    WINDOWPLACEMENT placement{};
    placement.length = sizeof(placement);
    if (!GetWindowPlacement(window_, &placement)) return;
    const auto rc = placement.rcNormalPosition;
    const Json data = Json::Object{
        {"left", rc.left}, {"top", rc.top}, {"right", rc.right}, {"bottom", rc.bottom},
        {"maximized", placement.showCmd == SW_SHOWMAXIMIZED}
    };
    writeFileAtomic(localDataDir() / options_.placement, dumpJson(data), nullptr);
}

void Window::show(int command) {
    if (const auto bytes = readFile(localDataDir() / options_.placement)) {
        if (const auto data = parseJson(*bytes)) {
            const auto coordinate = [&](const char* key) { return static_cast<LONG>(std::clamp((*data)[key].asInt(), int64_t{-32768}, int64_t{32768})); };
            const RECT area{coordinate("left"), coordinate("top"), coordinate("right"), coordinate("bottom")};
            if (area.right - area.left >= options_.smallest.cx && area.bottom - area.top >= options_.smallest.cy &&
                MonitorFromRect(&area, MONITOR_DEFAULTTONULL)) {
                WINDOWPLACEMENT placement{};
                placement.length = sizeof(placement);
                placement.showCmd = (*data)["maximized"].asBool() ? SW_SHOWMAXIMIZED : command == SW_SHOWNOACTIVATE ? SW_SHOWNOACTIVATE : SW_SHOWNORMAL;
                placement.rcNormalPosition = area;
                SetWindowPlacement(window_, &placement);
                return;
            }
        }
    }
    ShowWindow(window_, command);
}

void Window::finishIfReady() {
    if (!closed_ || browser_->initializing) return;
    if (options_.sharedBrowser || GetTickCount64() - closedAt_ > exitLimit || (!browser_->id && !browser_->exitEvent) ||
        (browser_->process && WaitForSingleObject(browser_->process.get(), 0) == WAIT_OBJECT_0)) {
        DestroyWindow(window_);
    } else if (browser_->process) {
        SetTimer(window_, processTimer, 100, nullptr);
    }
}

void Window::hide() {
    if (!IsWindowVisible(window_)) return;
    try { savePlacement(); } catch (const std::exception&) {}
    ShowWindow(window_, SW_HIDE);
}

void Window::close() {
    if (closed_) return;
    closed_ = true;
    closedAt_ = GetTickCount64();
    KillTimer(window_, closeTimer);
    hide();
    browser_->view.Reset();
    if (browser_->controller) browser_->controller->Close();
    browser_->controller.Reset();
    finishIfReady();
}

void Window::error(std::string_view name) {
    exitCode_ = 1;
    MessageBoxW(window_, text(options_.errorPrefix + std::string(name)).c_str(), title().c_str(), MB_ICONERROR | MB_OK);
    close();
}

long Window::limit() {
    ComPtr<ICoreWebView2Settings> settings;
    ComPtr<ICoreWebView2_4> downloads;
    auto& view = browser_->view;
    if (FAILED(view->get_Settings(&settings)) || FAILED(view.As(&downloads))) return E_NOINTERFACE;
    settings->put_AreHostObjectsAllowed(FALSE);
    settings->put_AreDevToolsEnabled(FALSE);
    settings->put_AreDefaultContextMenusEnabled(FALSE);
    settings->put_AreDefaultScriptDialogsEnabled(FALSE);
    settings->put_IsStatusBarEnabled(FALSE);
    settings->put_IsZoomControlEnabled(FALSE);
    ComPtr<ICoreWebView2Settings3> keys;
    if (SUCCEEDED(settings.As(&keys))) keys->put_AreBrowserAcceleratorKeysEnabled(FALSE);
    EventRegistrationToken token{};
    const auto navigation = Callback<ICoreWebView2NavigationStartingEventHandler>(
        [](ICoreWebView2*, ICoreWebView2NavigationStartingEventArgs* args) -> HRESULT {
            PWSTR address = nullptr;
            args->get_Uri(&address);
            const auto uri = owned(address);
            return args->put_Cancel(!uri || !allowedPage(uri.get()));
        });
    const auto noFrames = Callback<ICoreWebView2NavigationStartingEventHandler>(
        [](ICoreWebView2*, ICoreWebView2NavigationStartingEventArgs* args) -> HRESULT { return args->put_Cancel(TRUE); });
    const auto noWindows = Callback<ICoreWebView2NewWindowRequestedEventHandler>(
        [](ICoreWebView2*, ICoreWebView2NewWindowRequestedEventArgs* args) -> HRESULT { return args->put_Handled(TRUE); });
    const auto noPermissions = Callback<ICoreWebView2PermissionRequestedEventHandler>(
        [](ICoreWebView2*, ICoreWebView2PermissionRequestedEventArgs* args) -> HRESULT {
            return args->put_State(COREWEBVIEW2_PERMISSION_STATE_DENY);
        });
    const auto noDownloads = Callback<ICoreWebView2DownloadStartingEventHandler>(
        [](ICoreWebView2*, ICoreWebView2DownloadStartingEventArgs* args) -> HRESULT { return args->put_Cancel(TRUE); });
    return FAILED(view->add_NavigationStarting(navigation.Get(), &token)) ||
        FAILED(view->add_FrameNavigationStarting(noFrames.Get(), &token)) ||
        FAILED(view->add_NewWindowRequested(noWindows.Get(), &token)) ||
        FAILED(view->add_PermissionRequested(noPermissions.Get(), &token)) ||
        FAILED(downloads->add_DownloadStarting(noDownloads.Get(), &token)) ? E_FAIL : S_OK;
}

long Window::configure() {
    auto& view = browser_->view;
    if (FAILED(browser_->controller->get_CoreWebView2(&view))) return E_FAIL;
    view->get_BrowserProcessId(&browser_->id);
    if (browser_->id) browser_->process.reset(OpenProcess(SYNCHRONIZE, FALSE, browser_->id));
    ComPtr<ICoreWebView2_3> mapped;
    if (FAILED(view.As(&mapped))) return E_NOINTERFACE;
    const auto folder = executableDir() / options_.folder;
    if (FAILED(mapped->SetVirtualHostNameToFolderMapping(L"multitool.local", folder.c_str(),
        COREWEBVIEW2_HOST_RESOURCE_ACCESS_KIND_DENY)) || FAILED(limit())) return E_FAIL;
    EventRegistrationToken token{};
    const auto finished = Callback<ICoreWebView2WindowCloseRequestedEventHandler>(
        [this](ICoreWebView2*, IUnknown*) -> HRESULT {
            if (closing_) PostMessageW(window_, pageFinished, 0, 0);
            return S_OK;
        });
    const auto messages = Callback<ICoreWebView2WebMessageReceivedEventHandler>(
        [this](ICoreWebView2*, ICoreWebView2WebMessageReceivedEventArgs* args) -> HRESULT {
            PWSTR source = nullptr;
            PWSTR body = nullptr;
            args->get_Source(&source);
            const auto uri = owned(source);
            if (!uri || !allowedPage(uri.get()) || FAILED(args->get_WebMessageAsJson(&body))) return S_OK;
            const auto message = owned(body);
            if (!message) return S_OK;
            if (const auto bytes = wideToUtf8(message.get())) receive(*bytes, droppedFiles(args));
            return S_OK;
        });
    const auto failures = Callback<ICoreWebView2ProcessFailedEventHandler>(
        [this](ICoreWebView2*, ICoreWebView2ProcessFailedEventArgs* args) -> HRESULT {
            COREWEBVIEW2_PROCESS_FAILED_KIND kind{};
            if (SUCCEEDED(args->get_ProcessFailedKind(&kind))) pageFailed(kind);
            return S_OK;
        });
    if (FAILED(view->add_ProcessFailed(failures.Get(), &token)) ||
        FAILED(view->add_WindowCloseRequested(finished.Get(), &token)) ||
        FAILED(view->add_WebMessageReceived(messages.Get(), &token))) return E_FAIL;
    appearance();
    bounds();
    return view->Navigate(pageAddress.data());
}

long Window::controllerReady(long result, ICoreWebView2Controller* controller) {
    browser_->initializing = false;
    browser_->controller = controller;
    if (closed_) {
        if (controller) {
            if (SUCCEEDED(controller->get_CoreWebView2(&browser_->view))) browser_->view->get_BrowserProcessId(&browser_->id);
            browser_->view.Reset();
            controller->Close();
            browser_->controller.Reset();
        }
        if (!browser_->id) browser_->exitEvent = false;
        if (!browser_->id || options_.sharedBrowser) finishIfReady();
    } else if (FAILED(result) || !controller || FAILED(configure())) {
        if (!browser_->id) browser_->exitEvent = false;
        error("webview");
    }
    return S_OK;
}

long Window::environmentReady(long result, ICoreWebView2Environment* environment) {
    if (FAILED(result) || !environment || closed_) {
        browser_->initializing = false;
        if (!closed_) error("webview");
        else finishIfReady();
        return S_OK;
    }
    browser_->environment = environment;
    ComPtr<ICoreWebView2Environment5> lifetime;
    if (FAILED(browser_->environment.As(&lifetime))) {
        browser_->initializing = false;
        error("webview");
        return S_OK;
    }
    EventRegistrationToken token{};
    const auto exited = Callback<ICoreWebView2BrowserProcessExitedEventHandler>(
        [this](ICoreWebView2Environment*, ICoreWebView2BrowserProcessExitedEventArgs* args) -> HRESULT {
            UINT id = 0;
            args->get_BrowserProcessId(&id);
            if (browser_->id && id != browser_->id) return S_OK;
            PostMessageW(window_, closed_ ? browserExited : browserLost, 0, 0);
            return S_OK;
        });
    browser_->exitEvent = SUCCEEDED(lifetime->add_BrowserProcessExited(exited.Get(), &token));
    const auto made = Callback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>(
        [this](HRESULT status, ICoreWebView2Controller* controller) -> HRESULT { return controllerReady(status, controller); });
    if (FAILED(environment->CreateCoreWebView2Controller(window_, made.Get()))) {
        browser_->initializing = false;
        browser_->exitEvent = false;
        error("webview");
    }
    return S_OK;
}

void Window::start() {
    DWORD session = 0;
    ProcessIdToSessionId(GetCurrentProcessId(), &session);
    const auto profile = localDataDir() / options_.profile / std::to_wstring(session);
    const auto ready = Callback<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler>(
        [this](HRESULT result, ICoreWebView2Environment* environment) -> HRESULT { return environmentReady(result, environment); });
    const auto options = Microsoft::WRL::Make<CoreWebView2EnvironmentOptions>();
    if (!options || FAILED(options->put_AdditionalBrowserArguments(L"--host-resolver-rules=\"MAP * ~NOTFOUND\"")) ||
        FAILED(CreateCoreWebView2EnvironmentWithOptions(nullptr, profile.c_str(), options.Get(), ready.Get()))) {
        browser_->initializing = false;
        error("webview");
    }
}

LRESULT Window::message(UINT message, WPARAM wParam, LPARAM lParam) {
    switch (message) {
    case WM_GETMINMAXINFO: {
        const auto info = reinterpret_cast<MINMAXINFO*>(lParam);
        const auto dpi = static_cast<int>(GetDpiForWindow(window_));
        info->ptMinTrackSize = {MulDiv(options_.smallest.cx, dpi, 96), MulDiv(options_.smallest.cy, dpi, 96)};
        return 0;
    }
    case WM_SIZE: bounds(); return 0;
    case WM_DPICHANGED: {
        const auto rc = reinterpret_cast<const RECT*>(lParam);
        SetWindowPos(window_, nullptr, rc->left, rc->top, rc->right - rc->left, rc->bottom - rc->top, SWP_NOZORDER | SWP_NOACTIVATE);
        return 0;
    }
    case WM_SETTINGCHANGE: appearance(); return 0;
    case WM_CLOSE:
        if (closing_ || (browser_->view && !mayClose())) return 0;
        if (browser_->view) {
            closing_ = true;
            hide();
            leaving();
            post(Json::Object{{"event", "closing"}});
            SetTimer(window_, closeTimer, closeLimit, nullptr);
        } else close();
        return 0;
    case WM_TIMER:
        if (wParam == closeTimer) close();
        else if (wParam == processTimer) finishIfReady();
        else handle(message, wParam, lParam);
        return 0;
    case browserExited: DestroyWindow(window_); return 0;
    case browserLost:
        browser_->initializing = false;
        browser_->id = 0;
        browser_->exitEvent = false;
        error("webview");
        return 0;
    case pageFinished: close(); return 0;
    case pageLost: error("page"); return 0;
    case WM_DESTROY: PostQuitMessage(exitCode_); return 0;
    default: return handle(message, wParam, lParam) ? 0 : DefWindowProcW(window_, message, wParam, lParam);
    }
}

LRESULT CALLBACK Window::procedure(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    if (message == WM_NCCREATE) {
        const auto self = static_cast<Window*>(reinterpret_cast<CREATESTRUCTW*>(lParam)->lpCreateParams);
        self->window_ = window;
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    const auto self = reinterpret_cast<Window*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    return self ? self->message(message, wParam, lParam) : DefWindowProcW(window, message, wParam, lParam);
}

bool Window::available() {
    PWSTR version = nullptr;
    const auto runtime = GetAvailableCoreWebView2BrowserVersionString(nullptr, &version);
    const auto found = owned(version);
    if (FAILED(runtime) || !found) {
        MessageBoxW(nullptr, text(options_.errorPrefix + "runtime").c_str(), title().c_str(), MB_ICONERROR | MB_OK);
        return false;
    }
    if (!std::filesystem::is_regular_file(executableDir() / options_.folder / L"index.html")) {
        MessageBoxW(nullptr, text(options_.errorPrefix + "assets").c_str(), title().c_str(), MB_ICONERROR | MB_OK);
        return false;
    }
    browserVersion_ = found.get();
    return true;
}

bool Window::create(HINSTANCE instance, int command) {
    const auto icon = LoadIconW(instance, MAKEINTRESOURCEW(IDI_MULTITOOL));
    const WNDCLASSW type{0, procedure, 0, 0, instance, icon, LoadCursorW(nullptr, IDC_ARROW), nullptr, nullptr, options_.className.c_str()};
    if (!RegisterClassW(&type)) return false;
    POINT pointer{};
    GetCursorPos(&pointer);
    const HMONITOR monitor = MonitorFromPoint(pointer, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO info{};
    info.cbSize = sizeof(info);
    GetMonitorInfoW(monitor, &info);
    UINT dpi = 96, vertical = 96;
    GetDpiForMonitor(monitor, MDT_EFFECTIVE_DPI, &dpi, &vertical);
    const int width = MulDiv(options_.size.cx, static_cast<int>(dpi), 96), height = MulDiv(options_.size.cy, static_cast<int>(dpi), 96);
    if (!CreateWindowExW(0, options_.className.c_str(), title().c_str(), WS_OVERLAPPEDWINDOW,
        info.rcWork.left + std::max(0L, (info.rcWork.right - info.rcWork.left - width) / 2),
        info.rcWork.top + std::max(0L, (info.rcWork.bottom - info.rcWork.top - height) / 2),
        width, height, nullptr, nullptr, instance, this)) return false;
    appearance();
    show(command);
    start();
    return true;
}

int Window::loop() {
    MSG message{};
    BOOL result = FALSE;
    while ((result = GetMessageW(&message, nullptr, 0, 0)) > 0) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    return result == -1 ? 1 : static_cast<int>(message.wParam);
}

}
