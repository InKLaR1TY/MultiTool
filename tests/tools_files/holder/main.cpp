#include <windows.h>
#include <shellapi.h>

#include <string>
#include <string_view>

namespace {

bool stubborn = false, adds = false, writes = false;
std::wstring place;
HANDLE file = INVALID_HANDLE_VALUE;

LRESULT CALLBACK answer(HWND window, UINT message, WPARAM first, LPARAM second) {
    if (message == WM_CLOSE && stubborn) return 0;
    if (message == WM_CLOSE && adds) CloseHandle(CreateFileW((place + L".new").c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr));
    if (message == WM_CLOSE && writes) {
        DWORD done = 0;
        SetFilePointer(file, 0, nullptr, FILE_END);
        WriteFile(file, "saved", 5, &done, nullptr);
    }
    if (message == WM_DESTROY) PostQuitMessage(0);
    return DefWindowProcW(window, message, first, second);
}

}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int) {
    int count = 0;
    auto** arguments = CommandLineToArgvW(GetCommandLineW(), &count);
    if (!arguments || count != 4) return 2;
    const std::wstring_view mode = arguments[1];
    const bool loose = mode == L"loose";
    if (mode == L"folder") {
        if (!SetCurrentDirectoryW(arguments[2])) return 3;
    } else {
        file = CreateFileW(arguments[2], GENERIC_READ | (loose ? 0 : GENERIC_WRITE), loose ? FILE_SHARE_READ | FILE_SHARE_WRITE : 0, nullptr, OPEN_EXISTING, 0, nullptr);
        if (file == INVALID_HANDLE_VALUE) return 4;
    }
    place = arguments[2];
    stubborn = mode == L"stubborn", adds = mode == L"adder", writes = mode == L"writer";
    if (stubborn || adds || writes || mode == L"polite" || mode == L"crowd") {
        WNDCLASSW type{};
        type.lpfnWndProc = answer;
        type.hInstance = instance;
        type.lpszClassName = L"MultiToolTestHolder";
        RegisterClassW(&type);
        for (int i = 0; i < (mode == L"crowd" ? 7 : 1); ++i) {
            const auto window = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_LAYERED | WS_EX_TRANSPARENT, type.lpszClassName, mode == L"crowd" ? (L"Window " + std::to_wstring(i)).c_str() : L"Test holder", WS_POPUP, -32000, -32000, 1, 1, nullptr, nullptr, instance, nullptr);
            SetLayeredWindowAttributes(window, 0, 0, LWA_ALPHA);
            ShowWindow(window, SW_SHOWNOACTIVATE);
        }
    }
    if (const auto ready = OpenEventW(EVENT_MODIFY_STATE, FALSE, arguments[3])) SetEvent(ready);
    SetTimer(nullptr, 0, 60000, [](HWND, UINT, UINT_PTR, DWORD) { PostQuitMessage(0); });
    MSG message{};
    while (GetMessageW(&message, nullptr, 0, 0) > 0) DispatchMessageW(&message);
    return 0;
}
