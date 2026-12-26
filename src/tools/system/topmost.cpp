#include "target.h"

namespace mt::system {

bool toggleTopmost(HWND window) {
    const auto on = [window] { return (GetWindowLongPtrW(window, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0; };
    requireControl(window);
    const bool next = !on();
    const auto place = [window](bool top) {
        if (!SetWindowPos(window, top ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE)) failWindows("tools.error.failed");
    };
    place(next);
    for (int attempt = 0; attempt < 3 && on() != next; ++attempt) {
        place(!next);
        place(next);
    }
    if (on() != next) throw web::ToolError("tools.window.refused");
    return next;
}

void addTopmost(web::Module& module) {
    module.operations["window.topmost.run"] = [](const Json&, web::Call& call) -> Json {
        const auto window = checkedWindow(call.target);
        const bool on = toggleTopmost(window);
        return Json::Object{{"message", on ? "tools.window.topmost_on" : "tools.window.topmost_off"}, {"value", windowTitle(window)}};
    };
}

}
