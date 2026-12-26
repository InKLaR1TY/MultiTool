#pragma once

#include "settings.h"
#include "win_handle.h"

#include <filesystem>
#include <memory>
#include <string>
#include <vector>

struct ICoreWebView2;
struct ICoreWebView2Controller;
struct ICoreWebView2Environment;

namespace mt::web {

struct WindowOptions {
    std::wstring className;
    std::wstring folder;
    std::wstring profile;
    std::wstring placement;
    std::string titleKey;
    std::string errorPrefix;
    SIZE size{980, 680};
    SIZE smallest{760, 520};
    bool sharedBrowser = false;
};

class Window {
public:
    static constexpr UINT firstMessage = WM_APP + 100;
    static constexpr UINT_PTR firstTimer = 100;

    explicit Window(WindowOptions options);
    virtual ~Window();
    Window(const Window&) = delete;
    Window& operator=(const Window&) = delete;

    bool available();
    bool create(HINSTANCE instance, int command);
    int loop();

    HWND window() const { return window_; }
    const std::wstring& browserVersion() const { return browserVersion_; }

protected:
    virtual const Json& settings() const = 0;
    virtual Theme theme() const = 0;
    virtual void receive(std::string_view message, const std::vector<std::filesystem::path>& dropped) = 0;
    virtual bool handle(UINT message, WPARAM wParam, LPARAM lParam);
    virtual std::wstring title() const;
    virtual bool mayClose() { return true; }
    virtual void leaving() {}
    virtual void reloading() {}

    void appearance();
    void post(const Json& data) const;
    bool closing() const { return closing_; }
    bool ready() const;

private:
    struct Browser;

    static LRESULT CALLBACK procedure(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
    LRESULT message(UINT message, WPARAM wParam, LPARAM lParam);
    void bounds() const;
    void savePlacement() const;
    void show(int command);
    void hide();
    void close();
    void error(std::string_view name);
    void finishIfReady();
    void pageFailed(int kind);
    void start();
    long environmentReady(long result, ICoreWebView2Environment* environment);
    long controllerReady(long result, ICoreWebView2Controller* controller);
    long configure();
    long limit();

    WindowOptions options_;
    std::unique_ptr<Browser> browser_;
    std::wstring browserVersion_;
    HWND window_ = nullptr;
    bool closing_ = false;
    bool closed_ = false;
    bool reloaded_ = false;
    ULONGLONG closedAt_ = 0;
    int exitCode_ = 0;
};

std::wstring text(std::string_view key);
void showError(std::string_view titleKey, std::string_view key);

}
