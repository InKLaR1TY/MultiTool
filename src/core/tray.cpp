#include "tray.h"

#include "i18n.h"
#include "resource.h"
#include "strings.h"

#include <shellapi.h>

#include <algorithm>
#include <array>
#include <cmath>

namespace mt::core {
namespace {

template<std::size_t Size>
void copyText(wchar_t (&target)[Size], std::wstring_view text) {
    auto size = std::min(text.size(), Size - 1);
    if (size && text[size - 1] >= 0xd800 && text[size - 1] <= 0xdbff) --size;
    std::copy_n(text.begin(), size, target);
    target[size] = L'\0';
}

HICON createTrayIcon(bool paused) {
    DWORD light = 0;
    DWORD valueSize = sizeof(light);
    RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
        L"SystemUsesLightTheme", RRF_RT_REG_DWORD, nullptr, &light, &valueSize);
    const HWND taskbar = FindWindowW(L"Shell_TrayWnd", nullptr);
    const int size = taskbar && GetDpiForWindow(taskbar) >= 144 ? 32 : 16;
    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = size;
    info.bmiHeader.biHeight = -size;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    void* bits = nullptr;
    const HBITMAP color = CreateDIBSection(nullptr, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
    std::array<BYTE, 128> empty{};
    const HBITMAP mask = CreateBitmap(size, size, 1, 1, empty.data());
    HICON icon = nullptr;
    if (color && mask) {
        auto* pixels = static_cast<std::uint32_t*>(bits);
        const auto component = [](unsigned value, unsigned alpha) { return (value * alpha + 127) / 255; };
        for (int y = 0; y < size; ++y) {
            for (int x = 0; x < size; ++x) {
                const float px = (x + 0.5f) * 24.0f / size - 12.0f;
                const float py = (y + 0.5f) * 24.0f / size - 12.0f;
                const float ax = std::abs(px);
                const float ay = std::abs(py);
                const float radius = std::sqrt(px * px + py * py);
                const float rings = std::min(std::abs(radius - 9.0f), std::abs(radius - 3.0f));
                const float spokes = std::max(std::min(ax, ay), std::max(3.0f - std::max(ax, ay), std::max(ax, ay) - 9.0f));
                const float distance = paused ? std::hypot(std::abs(ax - 3.0f), std::max(ay - 7.0f, 0.0f)) :
                    std::min(rings, spokes);
                const auto alpha = static_cast<unsigned>(255 * std::clamp(1.0f - (distance - 1.0f) * size / 24.0f, 0.0f, 1.0f));
                pixels[y * size + x] = (alpha << 24) | (component(light ? 0x1c : 255, alpha) << 16) |
                    (component(light ? 0x17 : 255, alpha) << 8) | component(light ? 0x24 : 255, alpha);
            }
        }
        ICONINFO iconInfo{TRUE, 0, 0, mask, color};
        icon = CreateIconIndirect(&iconInfo);
    }
    if (mask) DeleteObject(mask);
    if (color) DeleteObject(color);
    if (!icon) {
        icon = static_cast<HICON>(LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDI_MULTITOOL),
            IMAGE_ICON, size, size, LR_DEFAULTCOLOR));
    }
    return icon;
}

NOTIFYICONDATAW iconData(HWND window) {
    NOTIFYICONDATAW data{};
    data.cbSize = sizeof(data);
    data.hWnd = window;
    data.uID = 1;
    return data;
}

std::wstring title(std::string_view key) {
    return utf8ToWide(tr(key)).value_or(L"MultiTool");
}

}

Tray::~Tray() { clear(); }

void Tray::clear() {
    if (added_) {
        auto data = iconData(window_);
        Shell_NotifyIconW(NIM_DELETE, &data);
    }
    if (icon_) DestroyIcon(icon_);
    added_ = false;
    icon_ = nullptr;
}

bool Tray::refresh(HWND window, bool paused) {
    window_ = window;
    const HICON icon = createTrayIcon(paused);
    auto data = iconData(window_);
    data.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP | NIF_SHOWTIP;
    data.uCallbackMessage = trayMessage;
    data.hIcon = icon ? icon : icon_;
    copyText(data.szTip, paused ? L"MultiTool · " + title("menu.pause") : L"MultiTool");
    added_ = (added_ && Shell_NotifyIconW(NIM_MODIFY, &data)) || Shell_NotifyIconW(NIM_ADD, &data);
    if (added_) {
        data.uVersion = NOTIFYICON_VERSION_4;
        Shell_NotifyIconW(NIM_SETVERSION, &data);
    }
    if (icon) {
        if (icon_) DestroyIcon(icon_);
        icon_ = icon;
    }
    return added_;
}

bool Tray::notify(std::wstring_view heading, std::wstring_view message, bool error) const {
    auto data = iconData(window_);
    data.uFlags = NIF_INFO;
    data.dwInfoFlags = error ? NIIF_ERROR : NIIF_INFO;
    copyText(data.szInfoTitle, heading);
    copyText(data.szInfo, message);
    return added_ && Shell_NotifyIconW(NIM_MODIFY, &data);
}

TrayChoice Tray::popup(POINT point, bool paused, bool hasJobs, std::optional<bool> autoLayout) const {
    const HMENU menu = CreatePopupMenu();
    if (!menu) return TrayChoice::None;
    const auto add = [menu](TrayChoice item, std::string_view key, bool disabled = false, bool checked = false) {
        const auto label = title(key);
        return AppendMenuW(menu, MF_STRING | (disabled ? MF_GRAYED : 0) | (checked ? MF_CHECKED : 0), static_cast<UINT_PTR>(item), label.c_str()) != FALSE;
    };
    const bool ready = add(TrayChoice::Actions, "menu.show_menu") &&
        add(TrayChoice::Pause, paused ? "menu.resume" : "menu.pause") &&
        add(TrayChoice::Tasks, "menu.core.tasks", !hasJobs) &&
        (!autoLayout || add(TrayChoice::AutoLayout, "action.text.autolayout", paused, *autoLayout)) &&
        add(TrayChoice::Settings, "menu.open_settings") && add(TrayChoice::Quit, "menu.quit");
    TrayChoice result = TrayChoice::None;
    if (ready) {
        SetForegroundWindow(window_);
        result = static_cast<TrayChoice>(TrackPopupMenuEx(menu, TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTBUTTON,
            point.x, point.y, window_, nullptr));
        PostMessageW(window_, WM_NULL, 0, 0);
    }
    DestroyMenu(menu);
    return result;
}

}
