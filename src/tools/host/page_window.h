#pragma once

#include "options.h"
#include "protocol.h"
#include "web/module_host.h"
#include "web/window.h"

#include <memory>

namespace mt::tools {

std::wstring windowClass(std::string_view tool);

class ToolWindow : public web::Window {
public:
    ToolWindow(const ToolInfo& tool, Task task, HWND target, Settings settings);
    ~ToolWindow() override;

    bool finish();

protected:
    const Json& settings() const override { return settings_.root; }
    Theme theme() const override { return settings_.theme(); }
    void receive(std::string_view message, const std::vector<std::filesystem::path>& dropped) override;
    bool handle(UINT message, WPARAM wParam, LPARAM lParam) override;
    bool mayClose() override;
    void leaving() override;
    void reloading() override;

private:
    struct Outbox;
    enum class Leave { Idle, Storing, Asking, Agreed };

    Json answer(const Request& request, const std::vector<std::filesystem::path>& dropped);
    Json state() const;
    void deliver();
    void setUnsaved(bool unsaved, bool settled);
    void askToStore();
    void decide();
    void endSession();

    const ToolInfo& tool_;
    Task task_;
    std::set<std::string> chosen_;
    HWND target_;
    Settings settings_;
    std::shared_ptr<Outbox> outbox_;
    web::ModuleHost host_, engines_;
    bool unsaved_ = false;
    Leave leave_ = Leave::Idle;
};

}
