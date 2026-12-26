#pragma once

#include "shared/win_handle.h"

#include <windows.h>

#include <filesystem>
#include <string>
#include <vector>

namespace mt::screen {

struct RecordOptions {
    RECT area{};
    int rate = 30;
    bool cursor = true;
};

RECT evenArea(RECT area);
std::vector<std::wstring> recordArguments(const RecordOptions& options, const std::filesystem::path& output);
std::vector<std::wstring> packArguments(const std::filesystem::path& source, const std::filesystem::path& output);
std::vector<std::wstring> paletteArguments(const std::filesystem::path& source, const std::filesystem::path& palette);
std::vector<std::wstring> gifArguments(const std::filesystem::path& source, const std::filesystem::path& palette, const std::filesystem::path& output);
std::wstring commandLine(const std::filesystem::path& program, const std::vector<std::wstring>& arguments);

class Child {
public:
    bool start(const std::filesystem::path& program, const std::vector<std::wstring>& arguments, std::string* error = nullptr);
    bool running() const;
    void finish();
    bool wait(DWORD milliseconds) const;
    DWORD exitCode() const;
    void kill();
    HANDLE handle() const { return process_.get(); }

private:
    WinHandle process_, job_, input_;
};

}
