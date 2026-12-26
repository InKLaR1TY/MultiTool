#include "target.h"

#include "shared/process_launch.h"

#include <dwmapi.h>

#include <algorithm>
#include <array>
#include <vector>

namespace mt::system {
namespace {

std::wstring classOf(HWND window) {
    wchar_t name[257]{};
    return {name, static_cast<std::size_t>(std::max(0, GetClassNameW(window, name, static_cast<int>(std::size(name)))))};
}

bool ownWindow(HWND window) {
    DWORD process = 0;
    GetWindowThreadProcessId(window, &process);
    const WinHandle handle(process ? OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, process) : nullptr);
    return handle && ownProgram(processPath(handle.get()));
}

bool listed(HWND window) {
    if (!IsWindowVisible(window) || shellWindow(window) || GetWindowTextLengthW(window) == 0) return false;
    DWORD cloaked = 0;
    if (SUCCEEDED(DwmGetWindowAttribute(window, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked) return false;
    const auto style = GetWindowLongPtrW(window, GWL_EXSTYLE);
    if ((style & WS_EX_TOOLWINDOW) || ((style & WS_EX_NOACTIVATE) && !(style & WS_EX_APPWINDOW))) return false;
    return !GetWindow(window, GW_OWNER) || (style & WS_EX_APPWINDOW);
}

}

bool shellWindow(HWND window) {
    static constexpr std::array names{std::wstring_view(L"Progman"), std::wstring_view(L"WorkerW"), std::wstring_view(L"Shell_TrayWnd"), std::wstring_view(L"Shell_SecondaryTrayWnd")};
    return window == GetShellWindow() || std::ranges::find(names, classOf(window)) != names.end();
}

HWND checkedWindow(HWND window) {
    if (!window) throw web::ToolError("tools.window.none");
    window = GetAncestor(window, GA_ROOT);
    if (!window) throw web::ToolError("tools.window.gone");
    if (shellWindow(window)) throw web::ToolError("tools.window.none");
    if (ownWindow(window)) throw web::ToolError("tools.window.own");
    if (IsHungAppWindow(window)) throw web::ToolError("tools.window.hung");
    return window;
}

HWND chosenWindow(const Json& input) {
    if (!input["window"].isInt()) throw web::ToolError("tools.window.none");
    return checkedWindow(reinterpret_cast<HWND>(static_cast<INT_PTR>(input["window"].asInt())));
}

void requireControl(HWND window) {
    if (SetWindowPos(window, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE)) return;
    const auto code = GetLastError();
    if (code == ERROR_ACCESS_DENIED) throw web::ToolError("tools.window.elevated");
    if (code == ERROR_INVALID_WINDOW_HANDLE) throw web::ToolError("tools.window.gone");
    failWindows("tools.error.failed", code);
}

std::string windowTitle(HWND window) {
    constexpr std::size_t limit = 60;
    wchar_t text[512]{};
    std::wstring title(text, static_cast<std::size_t>(std::max(0, GetWindowTextW(window, text, static_cast<int>(std::size(text))))));
    if (title.empty()) title = windowProgram(window);
    if (title.size() > limit) title = title.substr(0, limit - 1) + L'\x2026';
    return narrow(title);
}

Json windowList(HWND target) {
    struct Search { std::vector<HWND> found; } search;
    EnumWindows([](HWND window, LPARAM data) -> BOOL {
        if (listed(window)) reinterpret_cast<Search*>(data)->found.push_back(window);
        return TRUE;
    }, reinterpret_cast<LPARAM>(&search));
    if (target) target = GetAncestor(target, GA_ROOT);
    Json::Array items;
    for (const auto window : search.found) {
        if (ownWindow(window)) continue;
        items.emplace_back(Json::Object{{"id", static_cast<std::int64_t>(reinterpret_cast<INT_PTR>(window))}, {"title", windowTitle(window)},
            {"program", narrow(windowProgram(window))}, {"target", window == target}});
    }
    return Json::Object{{"windows", std::move(items)}};
}

RECT visibleBounds(HWND window) {
    RECT outer{}, inner{};
    if (!GetWindowRect(window, &outer)) throw web::ToolError("tools.window.gone");
    return SUCCEEDED(DwmGetWindowAttribute(window, DWMWA_EXTENDED_FRAME_BOUNDS, &inner, sizeof(inner))) && !IsRectEmpty(&inner) ? inner : outer;
}

void setVisibleBounds(HWND window, const RECT& bounds) {
    for (int pass = 0; pass < 2; ++pass) {
        RECT outer{};
        if (!GetWindowRect(window, &outer)) throw web::ToolError("tools.window.gone");
        const auto inner = visibleBounds(window);
        const RECT next{bounds.left - (inner.left - outer.left), bounds.top - (inner.top - outer.top), bounds.right + (outer.right - inner.right), bounds.bottom + (outer.bottom - inner.bottom)};
        if (!SetWindowPos(window, nullptr, next.left, next.top, next.right - next.left, next.bottom - next.top, SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER))
            failWindows("tools.error.failed");
    }
}

}
