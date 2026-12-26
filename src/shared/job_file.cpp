#include "job_file.h"

#include "paths.h"
#include "win_handle.h"

#include <objbase.h>

namespace mt {

std::filesystem::path writeJobFile(const Json& job, std::string* error) {
    GUID guid{};
    wchar_t name[39]{};
    if (FAILED(CoCreateGuid(&guid)) || !StringFromGUID2(guid, name, static_cast<int>(std::size(name)))) return {};
    auto file = dataDir() / L"jobs" / (std::wstring(name) + L".json");
    return writeFileAtomic(file, dumpJson(job), error) ? file : std::filesystem::path{};
}

std::optional<Json> takeJobFile(const std::filesystem::path& path, std::string& errorKey) {
    constexpr DWORD limit = 16 * 1024 * 1024;
    errorKey = "error.worker.job_read";
    const WinHandle file(CreateFileW(path.c_str(), GENERIC_READ | DELETE, 0, nullptr, OPEN_EXISTING,
        FILE_FLAG_DELETE_ON_CLOSE | FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
    if (!file) return std::nullopt;
    BY_HANDLE_FILE_INFORMATION info{};
    if (!GetFileInformationByHandle(file.get(), &info) ||
        (info.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY)) != 0)
        return std::nullopt;
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(file.get(), &size)) return std::nullopt;
    errorKey = "error.worker.job_invalid";
    if (size.QuadPart <= 0 || size.QuadPart > limit) return std::nullopt;
    std::string source(static_cast<std::size_t>(size.QuadPart), '\0');
    DWORD count = 0;
    if (!ReadFile(file.get(), source.data(), static_cast<DWORD>(source.size()), &count, nullptr) || count != source.size()) {
        errorKey = "error.worker.job_read";
        return std::nullopt;
    }
    std::string_view text(source);
    if (text.starts_with("\xEF\xBB\xBF")) text.remove_prefix(3);
    auto data = parseJson(text);
    if (data) errorKey.clear();
    return data;
}

bool ownJobFile(const std::filesystem::path& path) {
    const auto name = path.stem().native();
    GUID guid{};
    if (!path.is_absolute() || path.extension() != L".json" || name.size() != 38 || FAILED(IIDFromString(name.c_str(), &guid))) return false;
    for (const auto& base : {dataDir(), localDataDir()}) {
        std::error_code error;
        if (std::filesystem::equivalent(path.parent_path(), base / L"jobs", error)) return true;
    }
    return false;
}

}
