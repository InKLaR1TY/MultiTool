#include <windows.h>

#include <string>

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR line, int) {
    wchar_t target[1024];
    if (!wcsstr(line, L"--files") || !GetEnvironmentVariableW(L"MT_STUB_FILES", target, 1024)) return 0;
    std::string text;
    char part[4096];
    for (DWORD count = 0; ReadFile(GetStdHandle(STD_INPUT_HANDLE), part, sizeof(part), &count, nullptr) && count;) text.append(part, count);
    const auto draft = std::wstring(target) + L".tmp";
    const HANDLE file = CreateFileW(draft.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    DWORD written = 0;
    WriteFile(file, line, static_cast<DWORD>((wcslen(line) + 1) * sizeof(wchar_t)), &written, nullptr);
    WriteFile(file, text.data(), static_cast<DWORD>(text.size()), &written, nullptr);
    CloseHandle(file);
    MoveFileW(draft.c_str(), target);
    return 0;
}
