#include "place.h"
#include "target.h"

namespace mt::system {

bool sendToNextDisplay(HWND window) {
    const auto all = displays();
    if (all.size() < 2) return false;
    requireControl(window);
    if (IsIconic(window)) ShowWindow(window, SW_RESTORE);
    const bool maximized = IsZoomed(window);
    const auto& from = all[displayOf(all, window)];
    const auto& to = all[nextDisplay(all.size(), displayOf(all, window))];
    RECT current{};
    if (!GetWindowRect(window, &current)) throw web::ToolError("tools.window.gone");
    if (!maximized && EqualRect(&current, &from.area)) {
        setVisibleBounds(window, to.area);
        return true;
    }
    if (maximized) ShowWindow(window, SW_RESTORE);
    setVisibleBounds(window, moved(visibleBounds(window), from.work, to.work, static_cast<double>(to.dpi) / from.dpi));
    if (maximized) ShowWindow(window, SW_MAXIMIZE);
    return true;
}

void addMonitor(web::Module& module) {
    module.operations["window.monitor.run"] = [](const Json&, web::Call& call) -> Json {
        if (!sendToNextDisplay(checkedWindow(call.target))) throw web::ToolError("tools.window.one_display");
        return Json::Object{};
    };
}

}
