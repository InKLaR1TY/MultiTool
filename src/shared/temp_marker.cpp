#include "temp_marker.h"

#include "paths.h"
#include "strings.h"
#include "win_handle.h"

#include <atomic>
#include <charconv>
#include <vector>

namespace mt {
namespace {

constexpr ULONGLONG jobLifetime = 600ULL * 10'000'000;

std::filesystem::path markerFolder() {
    return localDataDir() / L"converting";
}

ULONGLONG ticks(FILETIME time) {
    return (static_cast<ULONGLONG>(time.dwHighDateTime) << 32) | time.dwLowDateTime;
}

bool ownerIsAlive(DWORD id, const std::filesystem::path& marker) {
    const WinHandle process(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE, id));
    if (!process) return GetLastError() != ERROR_INVALID_PARAMETER;
    if (WaitForSingleObject(process.get(), 0) == WAIT_OBJECT_0) return false;
    FILETIME started{}, exited{}, kernel{}, user{};
    WIN32_FILE_ATTRIBUTE_DATA file{};
    if (!GetProcessTimes(process.get(), &started, &exited, &kernel, &user) ||
        !GetFileAttributesExW(marker.c_str(), GetFileExInfoStandard, &file)) return true;
    return ticks(started) <= ticks(file.ftCreationTime);
}

bool removeTarget(const std::filesystem::path& path) {
    const auto flags = GetFileAttributesW(path.c_str());
    if (flags == INVALID_FILE_ATTRIBUTES) {
        const auto code = GetLastError();
        return code == ERROR_FILE_NOT_FOUND || code == ERROR_PATH_NOT_FOUND;
    }
    if (flags & FILE_ATTRIBUTE_REPARSE_POINT) return true;
    if (!(flags & FILE_ATTRIBUTE_DIRECTORY)) return DeleteFileW(path.c_str()) != 0;
    std::error_code error;
    std::filesystem::remove_all(path, error);
    return !error;
}

bool ours(const std::filesystem::path& path) {
    const auto name = path.filename().native();
    return path.is_absolute() && (name.starts_with(L".mt-") || name.starts_with(L".multitool-"));
}

std::vector<std::filesystem::path> entries(const std::filesystem::path& folder) {
    std::vector<std::filesystem::path> found;
    std::error_code error;
    for (std::filesystem::directory_iterator it(folder, error), end; !error && it != end; it.increment(error)) found.push_back(it->path());
    return found;
}

void removeForgottenJobs() {
    FILETIME now{};
    GetSystemTimeAsFileTime(&now);
    for (const auto& file : entries(dataDir() / L"jobs")) {
        WIN32_FILE_ATTRIBUTE_DATA info{};
        if (file.extension() != L".json" || !GetFileAttributesExW(file.c_str(), GetFileExInfoStandard, &info)) continue;
        if (ticks(info.ftLastWriteTime) + jobLifetime < ticks(now)) DeleteFileW(file.c_str());
    }
}

}

TempMarker::TempMarker(const std::filesystem::path& target) {
    static std::atomic<unsigned> sequence{0};
    const auto name = wideToUtf8(target.native());
    if (!name) return;
    const auto marker = markerFolder() / (std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(++sequence));
    if (writeFileAtomic(marker, *name)) marker_ = marker;
}

void TempMarker::release() {
    if (!marker_.empty()) DeleteFileW(marker_.c_str());
    marker_.clear();
}

void removeAbandonedTempFiles() {
    for (const auto& marker : entries(markerFolder())) {
        const auto name = wideToUtf8(marker.filename().native()).value_or("");
        DWORD owner = 0;
        const auto parsed = std::from_chars(name.data(), name.data() + name.size(), owner);
        if (parsed.ec != std::errc{} || parsed.ptr == name.data() + name.size() || *parsed.ptr != '-') continue;
        if (ownerIsAlive(owner, marker)) continue;
        const auto text = readFile(marker);
        const auto path = text ? utf8ToWide(*text) : std::nullopt;
        if (text && (!path || !ours(*path) || removeTarget(*path))) DeleteFileW(marker.c_str());
    }
    removeForgottenJobs();
}

}
