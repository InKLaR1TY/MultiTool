#include <windows.h>

#include <string>

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR arguments, int) {
    wchar_t data[32768]{};
    if (!GetEnvironmentVariableW(L"MULTITOOL_DATA_DIR", data, static_cast<DWORD>(std::size(data)))) return 2;
    const auto file = CreateFileW((std::wstring(data) + L"\\palette.log").c_str(), FILE_APPEND_DATA,
        FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_ALWAYS, 0, nullptr);
    if (file == INVALID_HANDLE_VALUE) return 3;
    const auto line = std::wstring(arguments) + L"\n";
    DWORD written = 0;
    WriteFile(file, line.data(), static_cast<DWORD>(line.size() * sizeof(wchar_t)), &written, nullptr);
    CloseHandle(file);
    Sleep(300);
    return 0;
}
