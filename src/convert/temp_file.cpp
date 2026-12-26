#include "engine.h"

#include "shared/strings.h"
#include "shared/win_handle.h"

#include <atomic>

namespace mt {

std::filesystem::path extendedPath(const std::filesystem::path& path) {
    std::error_code error;
    if (path.native().starts_with(L"\\\\?\\")) return path;
    const auto absolute = std::filesystem::absolute(path, error);
    if (error || absolute.empty()) return path;
    if (absolute.native().starts_with(L"\\\\.\\")) return absolute;
    if (absolute.native().starts_with(L"\\\\")) return L"\\\\?\\UNC\\" + absolute.native().substr(2);
    return L"\\\\?\\" + absolute.native();
}

namespace convert {

bool TempFile::create(const std::filesystem::path& directory, std::wstring_view extension, std::string& detail) {
    static std::atomic<unsigned> sequence{0};
    for (unsigned attempt = 0; attempt < 4096; ++attempt) {
        const auto id = std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(++sequence);
        const auto candidate = directory / (L".mt-" + id + L"." + std::wstring(extension));
        const WinHandle handle(CreateFileW(candidate.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
            FILE_ATTRIBUTE_NORMAL, nullptr));
        if (!handle) {
            const DWORD code = GetLastError();
            if (code == ERROR_FILE_EXISTS) continue;
            detail = std::to_string(code);
            return false;
        }
        path_ = candidate;
        marker_ = TempMarker(candidate);
        return true;
    }
    detail = std::to_string(ERROR_FILE_EXISTS);
    return false;
}

void TempFile::release() {
    path_.clear();
    marker_.release();
}

TempFile::~TempFile() {
    if (path_.empty()) return;
    if (DeleteFileW(path_.c_str()) || GetLastError() == ERROR_FILE_NOT_FOUND || GetLastError() == ERROR_PATH_NOT_FOUND) release();
}

}
}
