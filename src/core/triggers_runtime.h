#pragma once

#include "shared/ipc.h"

#include <windows.h>

#include <memory>

namespace mt::core {

class TriggerRuntime {
public:
    using Action = std::function<PipeReply(std::string_view, const Json&)>;
    using Notice = std::function<void(std::string_view, std::string_view)>;
    static constexpr UINT message = WM_APP + 12;
    static constexpr UINT_PTR timer = 9;

    TriggerRuntime();
    ~TriggerRuntime();
    void configure(HWND window, bool active, const Json& settings, std::wstring_view pipe, Action action, Notice notice);
    void stop();
    void tick(bool clockMoved = false);
    void zoneChanged();
    void device(WPARAM event, LPARAM data);
    void report(const Json& payload);
    PipeReply request(std::string_view type, const Json& payload);

private:
    struct State;
    std::unique_ptr<State> state_;
};

}
