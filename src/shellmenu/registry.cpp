#include "shellmenu.h"
#include "shared/i18n.h"
#include "shared/modules.h"
#include "shared/paths.h"
#include "shared/settings.h"
#include "shared/strings.h"
#include "shared/win_error.h"

#include <shlobj.h>

namespace mt {
namespace {

constexpr wchar_t classesPath[] = L"Software\\Classes";
constexpr wchar_t menuPath[] = L"AllFilesystemObjects\\shell\\MultiTool";
constexpr wchar_t childrenPath[] = L"AllFilesystemObjects\\shell\\MultiTool\\ExtendedSubCommandsKey\\shell";
constexpr wchar_t formatsPath[] = L"AllFilesystemObjects\\shell\\MultiTool\\ExtendedSubCommandsKey\\shell\\01.convert\\ExtendedSubCommandsKey\\shell";

constexpr CLSID verbClass(unsigned char index) {
    return {0x67a6cab0, 0x1fb3, 0x4c53, {0x90, 0x7a, 0x8d, 0xe2, 0x97, 0xcd, 0x3a, index}};
}

constexpr ShellVerb verbs[] = {
    {L"01.png", "shell.format.png", "png", "convert.images", verbClass(1)},
    {L"02.jpg", "shell.format.jpg", "jpg", "convert.images", verbClass(2)},
    {L"03.bmp", "shell.format.bmp", "bmp", "convert.images", verbClass(3)},
    {L"04.gif", "shell.format.gif", "gif", "convert.images", verbClass(4)},
    {L"05.webp", "shell.format.webp", "webp", "convert.media", verbClass(5)},
    {L"06.mp4", "shell.format.mp4", "mp4", "convert.media", verbClass(6)},
    {L"07.mp3", "shell.format.mp3", "mp3", "convert.media", verbClass(7)},
    {L"02.copy_path", "action.file.copy_path", nullptr, "file.copy_path", verbClass(8)},
    {L"03.hash", "action.file.hash", nullptr, "file.hash", verbClass(9)},
    {L"04.all_actions", "action.core.show_menu", nullptr, "", verbClass(10)}
};

class Key {
public:
    ~Key() { if (value) RegCloseKey(value); }
    HKEY value = nullptr;
};

std::wstring classPath(REFCLSID clsid) {
    wchar_t value[39]{};
    StringFromGUID2(clsid, value, static_cast<int>(std::size(value)));
    return std::wstring(L"CLSID\\") + value;
}

std::wstring verbPath(const ShellVerb& verb) {
    return std::wstring(verb.format ? formatsPath : childrenPath) + L"\\" + verb.id;
}

LSTATUS setString(HKEY root, const std::wstring& path, const wchar_t* name, const std::wstring& value) {
    Key key;
    const auto status = RegCreateKeyExW(root, path.c_str(), 0, nullptr, 0, KEY_SET_VALUE, nullptr, &key.value, nullptr);
    if (status != ERROR_SUCCESS) return status;
    return RegSetValueExW(key.value, name, 0, REG_SZ, reinterpret_cast<const BYTE*>(value.c_str()),
        static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t)));
}

bool exists(HKEY root, const std::wstring& path, const wchar_t* value) {
    return RegGetValueW(root, path.c_str(), value, RRF_RT_REG_SZ, nullptr, nullptr, nullptr) == ERROR_SUCCESS;
}

std::optional<std::wstring> getString(HKEY root, const std::wstring& path, const wchar_t* name) {
    DWORD bytes = 0;
    if (RegGetValueW(root, path.c_str(), name, RRF_RT_REG_SZ, nullptr, nullptr, &bytes) != ERROR_SUCCESS) return std::nullopt;
    std::wstring value(bytes / sizeof(wchar_t), L'\0');
    if (RegGetValueW(root, path.c_str(), name, RRF_RT_REG_SZ, nullptr, value.data(), &bytes) != ERROR_SUCCESS) return std::nullopt;
    value.resize(bytes / sizeof(wchar_t) - 1);
    return value;
}

std::wstring serverCommand(const std::filesystem::path& executable, const ShellVerb& verb) {
    return L"\"" + executable.native() + L"\" --drop-target " + verb.id;
}

bool isSameFile(const std::filesystem::path& left, const std::filesystem::path& right) {
    std::error_code error;
    return equalsIgnoreCase(left.native(), right.native()) || std::filesystem::equivalent(left, right, error);
}

LSTATUS erase(HKEY root, const std::wstring& path) {
    const auto status = RegDeleteTreeW(root, path.c_str());
    return status == ERROR_FILE_NOT_FOUND || status == ERROR_PATH_NOT_FOUND ? ERROR_SUCCESS : status;
}

LSTATUS registerMenu(HKEY root, const std::filesystem::path& executable, std::string_view language) {
    const auto label = [language](std::string_view key) { return utf8ToWide(tr(key, language)).value_or(L""); };
    bool formats = false;
    for (const auto& verb : verbs) {
        if (!moduleInstalled(verb.module)) continue;
        formats = formats || verb.format;
        const auto clsid = classPath(verb.clsid);
        const auto server = clsid + L"\\LocalServer32";
        auto result = setString(root, server, nullptr, serverCommand(executable, verb));
        if (result == ERROR_SUCCESS) result = setString(root, server, L"ServerExecutable", executable.native());
        if (result != ERROR_SUCCESS) return result;

        const auto path = verbPath(verb);
        result = setString(root, path + L"\\DropTarget", L"CLSID", clsid.substr(6));
        if (result == ERROR_SUCCESS) result = setString(root, path, L"MultiSelectModel", L"Player");
        if (result == ERROR_SUCCESS) result = setString(root, path, L"MUIVerb", label(verb.titleKey));
        if (result != ERROR_SUCCESS) return result;
    }
    LSTATUS result = ERROR_SUCCESS;
    if (formats) result = setString(root, std::wstring(childrenPath) + L"\\01.convert", L"MultiSelectModel", L"Player");
    if (formats && result == ERROR_SUCCESS) {
        result = setString(root, std::wstring(childrenPath) + L"\\01.convert", L"MUIVerb", label("menu.convert"));
    }
    if (result == ERROR_SUCCESS) result = setString(root, menuPath, L"MultiSelectModel", L"Player");
    if (result == ERROR_SUCCESS) result = setString(root, menuPath, L"Icon", L"\"" + executable.native() + L"\",0");
    if (result == ERROR_SUCCESS) result = setString(root, menuPath, L"MUIVerb", label("menu.tray"));
    return result;
}

bool reportStatus(LSTATUS status, std::string* error, std::string_view operation) {
    if (error) error->clear();
    if (status != ERROR_SUCCESS) {
        reportWinError(error, operation, static_cast<DWORD>(status));
        return false;
    }
    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
    return true;
}

}

std::filesystem::path shellMenuExecutable() {
    return executableDir() / L"mt-shell.exe";
}

std::span<const ShellVerb> shellVerbs() {
    return verbs;
}

LSTATUS installShellMenu(HKEY classes, const std::filesystem::path& executable, std::string_view language) {
    if (!executable.is_absolute() || executable.native().find(L'"') != std::wstring::npos ||
        executable.native().find(L'\0') != std::wstring::npos) return ERROR_INVALID_NAME;
    if (const auto old = removeShellMenu(classes); old != ERROR_SUCCESS) return old;
    const auto result = registerMenu(classes, executable, language);
    if (result != ERROR_SUCCESS) {
        const auto cleanup = removeShellMenu(classes);
        if (cleanup != ERROR_SUCCESS) return cleanup;
    }
    return result;
}

LSTATUS removeShellMenu(HKEY classes) {
    auto result = erase(classes, menuPath);
    for (const auto& verb : verbs) {
        const auto status = erase(classes, classPath(verb.clsid));
        if (result == ERROR_SUCCESS) result = status;
    }
    return result;
}

ShellMenuState shellMenuState(HKEY classes, const std::filesystem::path& executable) {
    if (!exists(classes, menuPath, L"MUIVerb")) return ShellMenuState::NotInstalled;
    auto state = ShellMenuState::Installed;
    for (const auto& verb : verbs) {
        if (!moduleInstalled(verb.module)) continue;
        const auto clsid = classPath(verb.clsid);
        const auto server = clsid + L"\\LocalServer32";
        const auto registered = getString(classes, server, L"ServerExecutable");
        if (!registered || getString(classes, server, nullptr) != serverCommand(*registered, verb) ||
            getString(classes, verbPath(verb) + L"\\DropTarget", L"CLSID") != clsid.substr(6)) return ShellMenuState::NotInstalled;
        if (!isSameFile(*registered, executable)) state = ShellMenuState::InstalledElsewhere;
    }
    return state;
}

bool installShellMenu(std::string* error) {
    Key classes;
    auto result = RegCreateKeyExW(HKEY_CURRENT_USER, classesPath, 0, nullptr, 0, KEY_READ | KEY_WRITE,
        nullptr, &classes.value, nullptr);
    if (result == ERROR_SUCCESS) {
        result = installShellMenu(classes.value, shellMenuExecutable(), Settings::load().root["language"].asString());
    }
    return reportStatus(result, error, "shell.install");
}

bool removeShellMenu(std::string* error) {
    Key classes;
    auto result = RegOpenKeyExW(HKEY_CURRENT_USER, classesPath, 0, KEY_READ | KEY_WRITE, &classes.value);
    if (result == ERROR_SUCCESS) result = removeShellMenu(classes.value);
    else if (result == ERROR_FILE_NOT_FOUND || result == ERROR_PATH_NOT_FOUND) result = ERROR_SUCCESS;
    return reportStatus(result, error, "shell.remove");
}

ShellMenuState shellMenuState() {
    Key classes;
    return RegOpenKeyExW(HKEY_CURRENT_USER, classesPath, 0, KEY_READ, &classes.value) == ERROR_SUCCESS
        ? shellMenuState(classes.value, shellMenuExecutable()) : ShellMenuState::NotInstalled;
}

bool isShellMenuInstalled() {
    return shellMenuState() == ShellMenuState::Installed;
}

}
