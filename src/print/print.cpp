#include "print.h"

#include <windows.h>
#include <objbase.h>
#include <shlwapi.h>
#include <wrl.h>
#include <WebView2.h>
#include <WebView2EnvironmentOptions.h>

#include <format>
#include <memory>
#include <optional>
#include <system_error>
#include <thread>

namespace mt {
namespace {

using namespace std::chrono_literals;
using Microsoft::WRL::Callback;
using Microsoft::WRL::ComPtr;
using Clock = std::chrono::steady_clock;

constexpr wchar_t host[] = L"document.multitool", sourceHost[] = L"source.multitool";

class Profile {
public:
    Profile() {
        GUID id{};
        wchar_t name[40]{};
        if (FAILED(CoCreateGuid(&id)) || !StringFromGUID2(id, name, 40)) return;
        std::error_code error;
        auto folder = std::filesystem::temp_directory_path(error) / (std::wstring(L"MultiTool-print-") + name);
        if (!error && std::filesystem::create_directory(folder, error)) folder_ = std::move(folder);
    }
    ~Profile() {
        std::error_code error;
        for (int attempt = 0; !folder_.empty() && attempt < 50; ++attempt) {
            std::filesystem::remove_all(folder_, error);
            if (!error) return;
            std::this_thread::sleep_for(100ms);
        }
    }
    Profile(const Profile&) = delete;
    Profile& operator=(const Profile&) = delete;
    const std::filesystem::path& folder() const { return folder_; }

private:
    std::filesystem::path folder_;
};

struct WindowCloser {
    using pointer = HWND;
    void operator()(HWND window) const { DestroyWindow(window); }
};

class Printer {
public:
    Printer(const std::filesystem::path& folder, const std::wstring& page, const std::filesystem::path& pdf, const PageSetup& setup)
        : folder_(folder), page_(page), pdf_(pdf), setup_(setup) {}

    PrintResult run(std::chrono::milliseconds patience, std::stop_token stop) {
        const auto deadline = Clock::now() + patience;
        window_.reset(CreateWindowExW(0, L"STATIC", L"", 0, 0, 0, 800, 1100, HWND_MESSAGE, nullptr, nullptr, nullptr));
        if (profile_.folder().empty() || !window_) return failure("error.print.start", HRESULT_FROM_WIN32(GetLastError()));
        start();
        while (!result_) {
            if (stop.stop_requested()) result_ = PrintResult{"error.cancelled", {}};
            else if (Clock::now() >= deadline) result_ = PrintResult{"error.print.timeout", {}};
            else pump();
        }
        close();
        return *result_;
    }

private:
    static PrintResult failure(const char* key, HRESULT code) {
        return {key, std::format("0x{:08X}", static_cast<unsigned long>(code))};
    }

    void fail(const char* key, HRESULT code) { if (!result_) result_ = failure(key, code); }

    static void pump() {
        MsgWaitForMultipleObjectsEx(0, nullptr, 50, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
        MSG message{};
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
    }

    void start() {
        const auto options = Microsoft::WRL::Make<CoreWebView2EnvironmentOptions>();
        HRESULT made = options ? options->put_AdditionalBrowserArguments(L"--host-resolver-rules=\"MAP * ~NOTFOUND\"") : E_OUTOFMEMORY;
        if (SUCCEEDED(made)) {
            made = CreateCoreWebView2EnvironmentWithOptions(nullptr, profile_.folder().c_str(), options.Get(),
                Callback<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler>(
                    [this](HRESULT code, ICoreWebView2Environment* environment) -> HRESULT {
                        if (result_) return S_OK;
                        if (FAILED(code) || !environment) fail("error.print.webview", code);
                        else createView(environment);
                        return S_OK;
                    }).Get());
        }
        if (FAILED(made)) fail("error.print.webview", made);
    }

    void createView(ICoreWebView2Environment* environment) {
        environment_ = environment;
        ComPtr<ICoreWebView2Environment5> lifetime;
        if (SUCCEEDED(environment_.As(&lifetime))) {
            EventRegistrationToken token{};
            watched_ = SUCCEEDED(lifetime->add_BrowserProcessExited(Callback<ICoreWebView2BrowserProcessExitedEventHandler>(
                [this](ICoreWebView2Environment*, ICoreWebView2BrowserProcessExitedEventArgs*) -> HRESULT {
                    exited_ = true;
                    return S_OK;
                }).Get(), &token));
        }
        const auto made = environment_->CreateCoreWebView2Controller(window_.get(),
            Callback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>(
                [this](HRESULT code, ICoreWebView2Controller* controller) -> HRESULT {
                    if (FAILED(code) || !controller) fail("error.print.webview", code);
                    else if (result_) controller->Close();
                    else open(controller);
                    return S_OK;
                }).Get());
        if (FAILED(made)) fail("error.print.webview", made);
    }

    void open(ICoreWebView2Controller* controller) {
        controller_ = controller;
        controller_->put_Bounds({0, 0, 800, 1100});
        ComPtr<ICoreWebView2Settings> settings;
        ComPtr<ICoreWebView2_3> mapping;
        if (FAILED(controller_->get_CoreWebView2(&view_)) || FAILED(view_->get_Settings(&settings)) || FAILED(view_.As(&mapping)) ||
            FAILED(settings->put_IsScriptEnabled(FALSE)) || FAILED(settings->put_AreDefaultScriptDialogsEnabled(FALSE)) ||
            FAILED(settings->put_IsWebMessageEnabled(FALSE)) || FAILED(settings->put_AreHostObjectsAllowed(FALSE)) ||
            FAILED(mapping->SetVirtualHostNameToFolderMapping(host, folder_.c_str(), COREWEBVIEW2_HOST_RESOURCE_ACCESS_KIND_DENY))) {
            fail("error.print.webview", E_NOINTERFACE);
            return;
        }
        if (!setup_.resources.empty()) mapping->SetVirtualHostNameToFolderMapping(sourceHost, setup_.resources.c_str(), COREWEBVIEW2_HOST_RESOURCE_ACCESS_KIND_DENY_CORS);
        const auto root = std::wstring(L"https://") + host + L"/";
        EventRegistrationToken token{};
        view_->add_NavigationStarting(Callback<ICoreWebView2NavigationStartingEventHandler>(
            [root](ICoreWebView2*, ICoreWebView2NavigationStartingEventArgs* args) -> HRESULT {
                LPWSTR raw = nullptr;
                args->get_Uri(&raw);
                const std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> address(raw, CoTaskMemFree);
                return args->put_Cancel(!raw || !std::wstring_view(raw).starts_with(root));
            }).Get(), &token);
        view_->add_FrameNavigationStarting(Callback<ICoreWebView2NavigationStartingEventHandler>(
            [](ICoreWebView2*, ICoreWebView2NavigationStartingEventArgs* args) -> HRESULT { return args->put_Cancel(TRUE); }).Get(), &token);
        view_->add_ProcessFailed(Callback<ICoreWebView2ProcessFailedEventHandler>(
            [this](ICoreWebView2*, ICoreWebView2ProcessFailedEventArgs*) -> HRESULT {
                fail("error.print.webview", E_FAIL);
                return S_OK;
            }).Get(), &token);
        view_->add_NavigationCompleted(Callback<ICoreWebView2NavigationCompletedEventHandler>(
            [this](ICoreWebView2*, ICoreWebView2NavigationCompletedEventArgs* args) -> HRESULT {
                BOOL loaded = FALSE;
                args->get_IsSuccess(&loaded);
                if (loaded) print();
                else fail("error.print.page", E_FAIL);
                return S_OK;
            }).Get(), &token);
        const auto opened = view_->Navigate((root + page_).c_str());
        if (FAILED(opened)) fail("error.print.page", opened);
    }

    void print() {
        if (result_ || printing_) return;
        printing_ = true;
        ComPtr<ICoreWebView2Environment6> maker;
        ComPtr<ICoreWebView2_7> printer;
        ComPtr<ICoreWebView2PrintSettings> settings;
        const auto inches = [](double millimetres) { return millimetres / 25.4; };
        HRESULT made = environment_.As(&maker);
        if (SUCCEEDED(made)) made = view_.As(&printer);
        if (SUCCEEDED(made)) made = maker->CreatePrintSettings(&settings);
        if (SUCCEEDED(made)) made = settings->put_PageWidth(inches(setup_.widthMm));
        if (SUCCEEDED(made)) made = settings->put_PageHeight(inches(setup_.heightMm));
        if (SUCCEEDED(made)) made = settings->put_MarginTop(inches(setup_.topMm));
        if (SUCCEEDED(made)) made = settings->put_MarginRight(inches(setup_.rightMm));
        if (SUCCEEDED(made)) made = settings->put_MarginBottom(inches(setup_.bottomMm));
        if (SUCCEEDED(made)) made = settings->put_MarginLeft(inches(setup_.leftMm));
        if (SUCCEEDED(made)) made = settings->put_ShouldPrintBackgrounds(setup_.backgrounds);
        if (SUCCEEDED(made)) made = settings->put_ShouldPrintHeaderAndFooter(FALSE);
        if (SUCCEEDED(made)) {
            made = printer->PrintToPdf(pdf_.c_str(), settings.Get(), Callback<ICoreWebView2PrintToPdfCompletedHandler>(
                [this](HRESULT code, BOOL printed) -> HRESULT {
                    if (FAILED(code) || !printed) fail("error.print.write", code);
                    else if (!result_) result_ = PrintResult{};
                    return S_OK;
                }).Get());
        }
        if (FAILED(made)) fail("error.print.webview", made);
    }

    void close() {
        view_.Reset();
        if (controller_) controller_->Close();
        const bool opened = controller_ != nullptr;
        controller_.Reset();
        const auto deadline = Clock::now() + 5s;
        while (opened && watched_ && !exited_ && Clock::now() < deadline) pump();
        environment_.Reset();
    }

    const std::filesystem::path& folder_;
    const std::wstring& page_;
    const std::filesystem::path& pdf_;
    const PageSetup& setup_;
    Profile profile_;
    std::unique_ptr<HWND, WindowCloser> window_;
    ComPtr<ICoreWebView2Environment> environment_;
    ComPtr<ICoreWebView2Controller> controller_;
    ComPtr<ICoreWebView2> view_;
    std::optional<PrintResult> result_;
    bool watched_ = false, exited_ = false, printing_ = false;
};

}

PrintResult printToPdf(const std::filesystem::path& folder, const std::wstring& page, const std::filesystem::path& pdf,
    const PageSetup& setup, std::chrono::milliseconds patience, std::stop_token stop) {
    PrintResult result;
    std::thread([&] {
        const auto apartment = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        if (FAILED(apartment)) {
            result = {"error.print.start", {}};
            return;
        }
        result = Printer(folder, page, pdf, setup).run(patience, stop);
        CoUninitialize();
    }).join();
    if (!result.ok()) {
        std::error_code error;
        std::filesystem::remove(pdf, error);
    }
    return result;
}

}
