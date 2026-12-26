#include "paths.h"
#include "win_error.h"
#include "win_handle.h"

#include <shlobj.h>

#include <algorithm>
#include <atomic>
#include <stdexcept>
#include <system_error>

namespace mt {
namespace {

constexpr std::size_t maxFileSize = 16 * 1024 * 1024;
constexpr ULONGLONG replaceWait = 200;
std::filesystem::path assetsPlace;
constexpr wchar_t homeKey[] = L"Software\\MultiTool";

std::filesystem::path knownFolder(REFKNOWNFOLDERID id) {
    PWSTR value = nullptr;
    const HRESULT result = SHGetKnownFolderPath(id, KF_FLAG_DONT_VERIFY, nullptr, &value);
    if (FAILED(result)) throw std::runtime_error("SHGetKnownFolderPath (" + std::to_string(result) + ")");
    const std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> owned(value, CoTaskMemFree);
    return std::filesystem::path(value);
}

std::filesystem::path dataOverride() {
    const DWORD length = GetEnvironmentVariableW(L"MULTITOOL_DATA_DIR", nullptr, 0);
    if (length == 0) {
        const DWORD code = GetLastError();
        if (code == ERROR_ENVVAR_NOT_FOUND || code == ERROR_SUCCESS) return {};
        throw std::system_error(static_cast<int>(code), std::system_category(), "GetEnvironmentVariableW");
    }
    std::wstring value(length, L'\0');
    const DWORD copied = GetEnvironmentVariableW(L"MULTITOOL_DATA_DIR", value.data(), length);
    if (copied >= length) return dataOverride();
    value.resize(copied);
    return value;
}

std::optional<std::filesystem::path> homeValue(const wchar_t* name) {
    DWORD size = 0;
    if (RegGetValueW(HKEY_CURRENT_USER, homeKey, name, RRF_RT_REG_SZ, nullptr, nullptr, &size) != ERROR_SUCCESS) return std::nullopt;
    std::wstring value(size / sizeof(wchar_t), L'\0');
    if (RegGetValueW(HKEY_CURRENT_USER, homeKey, name, RRF_RT_REG_SZ, nullptr, value.data(), &size) != ERROR_SUCCESS) return std::nullopt;
    value.resize(wcsnlen(value.data(), value.size()));
    std::filesystem::path home(value);
    if (!home.is_absolute() || !home.has_root_name()) return std::nullopt;
    return home;
}

bool setHomeValue(const wchar_t* name, const std::filesystem::path& home) {
    HKEY key = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, homeKey, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &key, nullptr) != ERROR_SUCCESS) return false;
    const auto& value = home.native();
    const bool saved = RegSetValueExW(key, name, 0, REG_SZ, reinterpret_cast<const BYTE*>(value.c_str()),
        static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t))) == ERROR_SUCCESS && RegFlushKey(key) == ERROR_SUCCESS;
    RegCloseKey(key);
    return saved;
}

bool heldForMoment(const std::filesystem::path& file, DWORD code) {
    if (code == ERROR_SHARING_VIOLATION || code == ERROR_LOCK_VIOLATION) return true;
    if (code != ERROR_ACCESS_DENIED) return false;
    const DWORD flags = GetFileAttributesW(file.c_str());
    return flags == INVALID_FILE_ATTRIBUTES || !(flags & (FILE_ATTRIBUTE_READONLY | FILE_ATTRIBUTE_DIRECTORY));
}

std::filesystem::path tempName(const std::filesystem::path& file) {
    static std::atomic<unsigned long long> sequence{0};
    auto result = file;
    result += L".tmp-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(++sequence);
    return result;
}

}

std::filesystem::path executableDir() {
    for (DWORD size = MAX_PATH; size <= 32768; size = std::min(size * 2, 32768UL)) {
        std::wstring buffer(size, L'\0');
        const DWORD written = GetModuleFileNameW(nullptr, buffer.data(), size);
        if (!written) break;
        if (written < size) {
            buffer.resize(written);
            return std::filesystem::path(buffer).parent_path();
        }
        if (size == 32768) break;
    }
    throw std::system_error(static_cast<int>(GetLastError()), std::system_category(), "GetModuleFileNameW");
}

std::filesystem::path assetsDir() {
    return assetsPlace.empty() ? executableDir() / L"assets" : assetsPlace;
}

void useAssets(std::filesystem::path folder) { assetsPlace = std::move(folder); }

bool isPortable() {
    const DWORD flags = GetFileAttributesW((executableDir() / L"portable.flag").c_str());
    if (flags == INVALID_FILE_ATTRIBUTES) {
        const DWORD code = GetLastError();
        if (code == ERROR_FILE_NOT_FOUND || code == ERROR_PATH_NOT_FOUND) return false;
        throw std::system_error(static_cast<int>(code), std::system_category(), "GetFileAttributesW");
    }
    return (flags & FILE_ATTRIBUTE_DIRECTORY) == 0;
}

std::optional<std::filesystem::path> savedHome() {
    const auto home = homeValue(L"Home");
    const auto next = homeValue(L"HomeNext");
    if (!next) return home;
    const auto present = [](const std::filesystem::path& path) { return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES; };
    return home && !present(*home) && present(*next) ? next : home;
}

bool saveHome(const std::filesystem::path& home) {
    if (!setHomeValue(L"Home", home)) return false;
    forgetAnnouncedHome();
    return true;
}

bool announceHome(const std::filesystem::path& home) { return setHomeValue(L"HomeNext", home); }

void forgetAnnouncedHome() { RegDeleteKeyValueW(HKEY_CURRENT_USER, homeKey, L"HomeNext"); }

std::filesystem::path defaultHome() { return knownFolder(FOLDERID_Profile) / L"MultiTool"; }

std::filesystem::path homeDir() {
    if (const auto overrideDir = dataOverride(); !overrideDir.empty()) return overrideDir;
    if (isPortable()) return executableDir();
    return savedHome().value_or(defaultHome());
}

std::filesystem::path legacyDataDir(bool local) {
    return knownFolder(local ? FOLDERID_LocalAppData : FOLDERID_RoamingAppData) / L"MultiTool";
}

namespace {

std::filesystem::path dataPlace(bool local) {
    if (const auto overrideDir = dataOverride(); !overrideDir.empty()) return overrideDir;
    if (isPortable()) return executableDir();
    if (const auto home = savedHome()) return *home / L"Data";
    if (GetFileAttributesW((legacyDataDir(false) / L"settings.json").c_str()) != INVALID_FILE_ATTRIBUTES) return legacyDataDir(local);
    return defaultHome() / L"Data";
}

}

std::filesystem::path dataDir() { return dataPlace(false); }

std::filesystem::path localDataDir() { return dataPlace(true); }

bool ownDataPlace() { return !dataOverride().empty(); }

std::wstring dataMark() {
    std::uint64_t hash = 0xCBF29CE484222325;
    auto place = std::filesystem::absolute(dataDir()).lexically_normal().native();
    while (place.ends_with(L'\\')) place.pop_back();
    CharLowerBuffW(place.data(), static_cast<DWORD>(place.size()));
    for (const wchar_t c : place) hash = (hash ^ c) * 0x100000001B3;
    return std::to_wstring(hash);
}

std::filesystem::path mediaDir(bool video) { return homeDir() / (video ? L"Recordings" : L"Screenshots"); }

std::optional<std::string> readFile(const std::filesystem::path& path, std::string* error, FileReadStatus* status) {
    if (error) error->clear();
    if (status) *status = FileReadStatus::Failed;
    const WinHandle file(CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
    if (!file) {
        const DWORD code = GetLastError();
        if (status && (code == ERROR_FILE_NOT_FOUND || code == ERROR_PATH_NOT_FOUND)) {
            *status = FileReadStatus::Missing;
        }
        reportWinError(error, "file.open", code);
        return std::nullopt;
    }
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(file.get(), &size)) {
        reportWinError(error, "file.size");
        return std::nullopt;
    }
    if (size.QuadPart < 0 || size.QuadPart > static_cast<LONGLONG>(maxFileSize)) {
        if (status) *status = FileReadStatus::TooLarge;
        reportWinError(error, "file.size", ERROR_FILE_TOO_LARGE);
        return std::nullopt;
    }
    std::string result(static_cast<std::size_t>(size.QuadPart), '\0');
    std::size_t position = 0;
    while (position < result.size()) {
        DWORD read = 0;
        if (!ReadFile(file.get(), result.data() + position, static_cast<DWORD>(result.size() - position), &read, nullptr)) {
            reportWinError(error, "file.read");
            return std::nullopt;
        }
        if (!read) {
            reportWinError(error, "file.read", ERROR_HANDLE_EOF);
            return std::nullopt;
        }
        position += read;
    }
    if (status) *status = FileReadStatus::Ok;
    return result;
}

bool writeFileAtomic(const std::filesystem::path& path, std::string_view contents, std::string* error) {
    if (error) error->clear();
    if (!path.has_filename()) {
        reportWinError(error, "file.replace", ERROR_INVALID_NAME);
        return false;
    }

    std::error_code directoryError;
    if (path.has_parent_path()) std::filesystem::create_directories(path.parent_path(), directoryError);
    if (directoryError) {
        if (error) *error = "file.create_directory (" + std::to_string(directoryError.value()) + ")";
        return false;
    }

    std::filesystem::path temp;
    WinHandle file;
    for (int attempt = 0; attempt < 128; ++attempt) {
        temp = tempName(path);
        file.reset(CreateFileW(temp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr));
        if (file) break;
        const DWORD code = GetLastError();
        if (code != ERROR_FILE_EXISTS && code != ERROR_ALREADY_EXISTS) {
            reportWinError(error, "file.create_temp", code);
            return false;
        }
    }
    if (!file) {
        reportWinError(error, "file.create_temp", ERROR_FILE_EXISTS);
        return false;
    }

    const auto fail = [&](std::string_view operation, DWORD code) {
        file.reset();
        if (!DeleteFileW(temp.c_str())) {
            const DWORD cleanupCode = GetLastError();
            reportWinError(error, operation, code);
            if (error) *error += "; file.remove_temp (" + std::to_string(cleanupCode) + ")";
            return false;
        }
        reportWinError(error, operation, code);
        return false;
    };

    while (!contents.empty()) {
        const DWORD amount = static_cast<DWORD>(std::min<std::size_t>(contents.size(), 1024 * 1024));
        DWORD written = 0;
        if (!WriteFile(file.get(), contents.data(), amount, &written, nullptr)) return fail("file.write", GetLastError());
        if (!written) return fail("file.write", ERROR_WRITE_FAULT);
        contents.remove_prefix(written);
    }
    if (!FlushFileBuffers(file.get())) return fail("file.flush", GetLastError());
    file.reset();
    const auto started = GetTickCount64();
    while (!MoveFileExW(temp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        const DWORD code = GetLastError();
        if (!heldForMoment(path, code) || GetTickCount64() - started >= replaceWait) return fail("file.replace", code);
        Sleep(10);
    }
    return true;
}

}
