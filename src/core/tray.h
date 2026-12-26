#pragma once

#include <windows.h>

#include <optional>
#include <string_view>

namespace mt::core {

inline constexpr UINT trayMessage = WM_APP + 7;

enum class TrayChoice : unsigned { None, Actions, Pause, Tasks, Settings, Quit, AutoLayout };

class Tray {
public:
    ~Tray();
    void clear();
    bool refresh(HWND window, bool paused);
    bool added() const { return added_; }
    bool notify(std::wstring_view title, std::wstring_view message, bool error = false) const;
    TrayChoice popup(POINT point, bool paused, bool hasJobs, std::optional<bool> autoLayout = {}) const;

private:
    HWND window_ = nullptr;
    HICON icon_ = nullptr;
    bool added_ = false;
};

}
