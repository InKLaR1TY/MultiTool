#pragma once

#include "integration.h"
#include "menu_window.h"
#include "options.h"
#include "ask_window.h"
#include "result_window.h"

#include <condition_variable>
#include <map>
#include <mutex>

namespace mt::palette {

class Dispatcher final : public Window {
public:
    Dispatcher();
    void post(std::function<void()> work);
    void background(std::function<std::function<void()>()> work);
    void after(UINT_PTR timer, UINT milliseconds, std::function<void()> work);
    void stop(UINT_PTR timer);

private:
    LRESULT message(UINT message, WPARAM wParam, LPARAM lParam) override;
    std::map<UINT_PTR, std::function<void()>> timers_;
};

struct Gathered {
    std::mutex mutex;
    std::condition_variable changed;
    std::optional<ActionContext> context;
    std::optional<ConvertTargets> targets;
    std::optional<CoreStatus> status;
    bool unanswered = false;
    std::string contextError;
};

void pumpUntil(const std::function<bool()>& done);
void handOver(MenuWindow* previous, PanelWindow& next, const std::function<void()>& open);

class App {
public:
    App(Options options, Settings settings);
    int run();

private:
    void gather(std::optional<std::vector<std::wstring>> files);
    void collect(std::chrono::milliseconds wait);
    void absorb();
    void arrived();
    void type(wchar_t character);
    void work(std::function<std::function<void()>()> task);
    void startSign();
    void stopSign();
    bool needsContext(const ActionInfo& info, const Invocation& call, bool hotkey) const;
    void show();
    void finishSession();
    void openPanel(MenuStyle style, POINT anchor, PanelWindow::Placement placement, std::wstring query);
    void control(WPARAM command, LPARAM point);
    void choose(const MenuNode& node);
    void leaveMenu(bool restoreFocus);
    void execute(Invocation call, bool hotkey);
    void replace(const ActionInfo& info, Json params, bool hotkey);
    void present(const ActionInfo& info, ActionResult result);
    std::optional<Json::Array> contextFiles();
    void ask(const ActionInfo& info, Json params);
    void queue(const std::string& action, const Json& params);
    void command(const std::string& action, const Json& params = {});
    void input(Invocation call);
    void manual(std::string action, std::string input);
    void result(ResultRequest request);
    void copy(std::string text);
    void toast(std::wstring title, std::wstring preview, ToastKind kind);
    void fail(std::string_view key);
    void quit(int code = 0);
    POINT cursor() const;

    Options options_;
    Settings settings_;
    POINT point_{};
    Dispatcher dispatcher_;
    MenuEvents events_;
    std::unique_ptr<MenuWindow> menu_, retired_;
    std::unique_ptr<PlatformSession> session_;
    std::unique_ptr<Canvas> canvas_;
    std::unique_ptr<Model> model_;
    std::shared_ptr<Gathered> gathered_ = std::make_shared<Gathered>();
    std::unique_ptr<ResultWindow> result_;
    std::unique_ptr<AskWindow> ask_;
    std::unique_ptr<ToastWindow> toast_;
    Theme theme_{};
    std::function<void()> waiting_;
    std::chrono::steady_clock::time_point gatheredAt_;
    bool shown_ = false, replacing_ = false, notified_ = false;
};

bool copyText(HWND owner, std::string_view text);
std::optional<std::string> clipboardText(HWND owner);
std::wstring previewText(std::string_view text);
int renderTest(const std::filesystem::path& directory);

}
