#include "surface.h"

#include "shared/i18n.h"
#include "shared/ipc.h"
#include "shared/log.h"
#include "shared/strings.h"

#include <objbase.h>

#include <thread>

namespace mt::screenapp {
namespace {

constexpr wchar_t surfaceClass[] = L"MultiTool.Screen";

}

void Surface::open(DWORD exStyle, RECT area, bool secret) {
    create(exStyle | WS_EX_TOPMOST | WS_EX_TOOLWINDOW, WS_POPUP, surfaceClass);
    SetClassLongPtrW(handle(), GCL_STYLE, CS_DBLCLKS);
    if (secret) SetWindowDisplayAffinity(handle(), WDA_EXCLUDEFROMCAPTURE);
    SetWindowPos(handle(), HWND_TOPMOST, area.left, area.top, area.right - area.left, area.bottom - area.top, SWP_NOACTIVATE);
}

void Surface::render() {
    RECT client{};
    GetClientRect(handle(), &client);
    const auto size = D2D1::SizeU(static_cast<UINT32>(std::max(1L, client.right)), static_cast<UINT32>(std::max(1L, client.bottom)));
    if (!target_) {
        const auto properties = D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_DEFAULT, D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE), 96, 96);
        if (FAILED(painter_.factory()->CreateHwndRenderTarget(properties, D2D1::HwndRenderTargetProperties(handle(), size, D2D1_PRESENT_OPTIONS_IMMEDIATELY), &target_))) return;
        painter_.attach(target_.Get());
    } else if (const auto old = target_->GetPixelSize(); old.width != size.width || old.height != size.height) target_->Resize(size);
    target_->BeginDraw();
    target_->SetTransform(D2D1::Matrix3x2F::Identity());
    draw(painter_);
    if (target_->EndDraw() == D2DERR_RECREATE_TARGET) {
        lost();
        painter_.attach(nullptr);
        target_.Reset();
        refresh();
    }
}

void Surface::paintNow() {
    render();
    ValidateRect(handle(), nullptr);
}

LRESULT Surface::message(UINT message, WPARAM wParam, LPARAM lParam) {
    if (message == WM_ERASEBKGND) return 1;
    if (message == WM_PAINT) {
        PAINTSTRUCT paint{};
        BeginPaint(handle(), &paint);
        render();
        EndPaint(handle(), &paint);
        return 0;
    }
    return Window::message(message, wParam, lParam);
}

std::wstring wide(std::string_view text) { return utf8ToWide(text).value_or(L""); }
std::wstring label(std::string_view key) { return wide(tr(key)); }

std::wstring label(std::string_view key, std::wstring_view value) {
    auto text = label(key);
    if (const auto at = text.find(L"%1"); at != text.npos) text.replace(at, 2, value);
    return text;
}

void notify(std::string_view key, std::wstring_view value, bool error) {
    const auto text = label(key, value);
    const auto reply = pipeRequest("notify", Json::Object{{"body", wideToUtf8(text).value_or("")}, {"error", error}});
    if (reply.ok) return;
    if (error) MessageBoxW(nullptr, text.c_str(), L"MultiTool", MB_OK | MB_ICONWARNING | MB_SETFOREGROUND);
}

bool pump() {
    MSG message{};
    while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
        if (message.message == WM_QUIT) {
            PostQuitMessage(static_cast<int>(message.wParam));
            return false;
        }
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    return true;
}

void pumpFor(DWORD milliseconds) {
    const auto end = GetTickCount64() + milliseconds;
    for (;;) {
        if (!pump()) return;
        const auto now = GetTickCount64();
        if (now >= end) return;
        MsgWaitForMultipleObjects(0, nullptr, FALSE, static_cast<DWORD>(end - now), QS_ALLINPUT);
    }
}

void inBackground(const std::function<void()>& work) {
    const WinHandle done(CreateEventW(nullptr, TRUE, FALSE, nullptr));
    std::jthread worker([&] {
        static_cast<void>(CoInitializeEx(nullptr, COINIT_MULTITHREADED));
        try { work(); }
        catch (...) { logEvent("screen.error.work", GetLastError()); }
        CoUninitialize();
        SetEvent(done.get());
    });
    HANDLE event = done.get();
    while (MsgWaitForMultipleObjects(1, &event, FALSE, INFINITE, QS_ALLINPUT) == WAIT_OBJECT_0 + 1) if (!pump()) break;
}

}
