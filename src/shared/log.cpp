#include "log.h"
#include "paths.h"
#include "win_error.h"
#include "win_handle.h"

#include <algorithm>
#include <cstdio>
#include <exception>

namespace mt {
namespace {

constexpr LONGLONG maxLogBytes = 1024 * 1024;
constexpr DWORD rotationWait = 200;

std::string timestamp() {
    SYSTEMTIME time{};
    GetLocalTime(&time);
    char text[32]{};
    sprintf_s(text, "%04u-%02u-%02u %02u:%02u:%02u.%03u ", time.wYear, time.wMonth, time.wDay,
        time.wHour, time.wMinute, time.wSecond, time.wMilliseconds);
    return text;
}

bool full(const std::filesystem::path& file, std::size_t extra) {
    WIN32_FILE_ATTRIBUTE_DATA data{};
    if (!GetFileAttributesExW(file.c_str(), GetFileExInfoStandard, &data)) return false;
    const LONGLONG size = (static_cast<LONGLONG>(data.nFileSizeHigh) << 32) | data.nFileSizeLow;
    return size + static_cast<LONGLONG>(extra) > maxLogBytes;
}

void rotate(const std::filesystem::path& directory, std::size_t extra) {
    const auto file = directory / L"multitool.log";
    if (!full(file, extra)) return;
    const WinHandle mutex(CreateMutexW(nullptr, FALSE, L"Local\\MultiTool.LogRotation"));
    const DWORD waited = mutex ? WaitForSingleObject(mutex.get(), rotationWait) : WAIT_FAILED;
    if (waited != WAIT_OBJECT_0 && waited != WAIT_ABANDONED) return;
    if (full(file, extra)) {
        MoveFileExW(file.c_str(), (directory / L"multitool.1.log").c_str(), MOVEFILE_REPLACE_EXISTING);
    }
    ReleaseMutex(mutex.get());
}

}

bool logEvent(std::string_view eventKey, unsigned long code, std::string* error) {
    if (error) error->clear();
    const auto valid = [](char ch) {
        return (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '.' || ch == '_';
    };
    if (eventKey.empty() || eventKey.size() > 64 || !std::ranges::all_of(eventKey, valid)) {
        reportWinError(error, "log.event", ERROR_INVALID_PARAMETER);
        return false;
    }
    try {
        const auto directory = localDataDir() / L"logs";
        std::error_code directoryError;
        std::filesystem::create_directories(directory, directoryError);
        if (directoryError) {
            if (error) *error = "log.create_directory (" + std::to_string(directoryError.value()) + ")";
            return false;
        }
        const auto line = timestamp() + std::string(eventKey) + ' ' + std::to_string(code) + '\n';
        rotate(directory, line.size());
        const WinHandle file(CreateFileW((directory / L"multitool.log").c_str(), FILE_APPEND_DATA,
            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr));
        if (!file) {
            reportWinError(error, "log.open");
            return false;
        }
        DWORD written = 0;
        if (!WriteFile(file.get(), line.data(), static_cast<DWORD>(line.size()), &written, nullptr)) {
            reportWinError(error, "log.write");
            return false;
        }
        if (written != line.size()) {
            reportWinError(error, "log.write", ERROR_WRITE_FAULT);
            return false;
        }
        return true;
    } catch (const std::exception& failure) {
        if (error) *error = failure.what();
        return false;
    }
}

}
