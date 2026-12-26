#include <windows.h>

#include <iostream>
#include <string>
#include <string_view>

int wmain(int argc, wchar_t** argv) {
    const std::wstring_view mode = argc > 1 ? argv[1] : L"";
    const auto say = [](std::wstring_view text) {
        std::string bytes(text.size() * 3, '\0');
        bytes.resize(static_cast<std::size_t>(WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), bytes.data(), static_cast<int>(bytes.size()), nullptr, nullptr)));
        std::cout << bytes << '\n';
    };
    if (mode == L"args") for (int i = 2; i < argc; ++i) say(argv[i]);
    if (mode == L"read") {
        std::string line, all;
        while (std::getline(std::cin, line)) all += line + "|";
        std::cout << all;
    }
    if (mode == L"fail") {
        std::cerr << "no such thing";
        return 7;
    }
    if (mode == L"write" && argc > 2) {
        const HANDLE file = CreateFileW(argv[2], FILE_APPEND_DATA, FILE_SHARE_READ, nullptr, OPEN_ALWAYS, 0, nullptr);
        DWORD done = 0;
        for (int i = 3; i < argc; ++i) WriteFile(file, argv[i], static_cast<DWORD>(wcslen(argv[i]) * sizeof(wchar_t)), &done, nullptr);
        CloseHandle(file);
    }
    if (mode == L"wait") Sleep(60000);
    if (mode == L"flood") for (int i = 0; i < 100000; ++i) std::cout << std::string(100, 'x') << '\n';
    if (mode == L"quiet") {
        STARTUPINFOW startup{sizeof(startup)};
        PROCESS_INFORMATION child{};
        std::wstring command = L"\"" + std::wstring(argv[0]) + L"\" wait";
        CreateProcessW(argv[0], command.data(), nullptr, nullptr, TRUE, 0, nullptr, nullptr, &startup, &child);
        std::cout << child.dwProcessId;
    }
    return 0;
}
