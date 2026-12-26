#include "programs.h"

#include "shared/ipc.h"
#include "shared/strings.h"
#include "shared/win_handle.h"

#include <shellapi.h>
#include <shlobj.h>
#include <tlhelp32.h>
#include <wrl/client.h>

#include <algorithm>

namespace mt::setup {
namespace {

std::filesystem::path resolved(const std::filesystem::path& path) {
    std::error_code error;
    auto result = std::filesystem::weakly_canonical(path, error);
    return error ? path : result;
}

constexpr wchar_t uninstallKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\MultiTool";
constexpr wchar_t runKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";

std::wstring registryText(const wchar_t* key, const wchar_t* name) {
    wchar_t value[2048]{};
    DWORD size = sizeof(value);
    return RegGetValueW(HKEY_CURRENT_USER, key, name, RRF_RT_REG_SZ, nullptr, value, &size) == ERROR_SUCCESS ? value : L"";
}

std::filesystem::path shortcutFile() {
    PWSTR value = nullptr;
    std::filesystem::path path;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Programs, KF_FLAG_CREATE, nullptr, &value))) path = std::filesystem::path(value) / L"MultiTool.lnk";
    CoTaskMemFree(value);
    return path;
}

std::filesystem::path imagePath(DWORD id) {
    const WinHandle process(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, id));
    if (!process) return {};
    std::wstring value(32768, L'\0');
    auto size = static_cast<DWORD>(value.size());
    if (!QueryFullProcessImageNameW(process.get(), 0, value.data(), &size)) return {};
    value.resize(size);
    return value;
}

bool finishRecording() {
    const auto open = [] { return WinHandle(OpenEventW(EVENT_MODIFY_STATE, FALSE, recordStopName().c_str())); };
    auto event = open();
    if (!event) return false;
    SetEvent(event.get());
    event.reset();
    for (int attempt = 0; attempt < 100 && open(); ++attempt) Sleep(100);
    return true;
}

struct CloseRequest { DWORD id; };

BOOL CALLBACK closeWindow(HWND window, LPARAM parameter) {
    DWORD owner = 0;
    GetWindowThreadProcessId(window, &owner);
    if (owner == reinterpret_cast<const CloseRequest*>(parameter)->id && IsWindowVisible(window)) PostMessageW(window, WM_CLOSE, 0, 0);
    return TRUE;
}

}

bool samePath(const std::filesystem::path& left, const std::filesystem::path& right) {
    const auto plain = [](const std::filesystem::path& path) {
        auto text = path.lexically_normal().make_preferred().native();
        while (text.size() > 3 && text.back() == L'\\') text.pop_back();
        return text;
    };
    return equalsIgnoreCase(plain(left), plain(right));
}

bool inside(const std::filesystem::path& folder, const std::filesystem::path& path) {
    for (auto current = path.lexically_normal(); current.has_relative_path(); current = current.parent_path()) if (samePath(current, folder)) return true;
    return samePath(folder, path);
}

std::vector<Running> runningFrom(const std::filesystem::path& folder) {
    std::vector<Running> result;
    const WinHandle snapshot(CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0));
    const auto real = resolved(folder);
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    if (!snapshot || !Process32FirstW(snapshot.get(), &entry)) return result;
    do {
        const std::wstring name = asciiLower(wideToUtf8(entry.szExeFile).value_or("")).starts_with("mt") ? entry.szExeFile : L"";
        if (name.empty() || entry.th32ProcessID == GetCurrentProcessId()) continue;
        const auto place = imagePath(entry.th32ProcessID).parent_path();
        if (!place.empty() && (samePath(place, folder) || samePath(resolved(place), real))) result.push_back({entry.th32ProcessID, name});
    } while (Process32NextW(snapshot.get(), &entry));
    return result;
}

bool stopPrograms(const std::filesystem::path& folder, const std::function<bool(const std::wstring&)>& wanted, std::string* busy) {
    const auto left = [&] {
        auto list = runningFrom(folder);
        std::erase_if(list, [&](const Running& item) { return !wanted(item.name); });
        return list;
    };
    auto list = left();
    if (list.empty()) return true;
    const auto named = [&](const wchar_t* name) {
        return std::ranges::any_of(list, [&](const Running& item) { return equalsIgnoreCase(item.name, name); });
    };
    if (named(L"mt-core.exe")) pipeRequest("quit", Json::Object{}, std::chrono::seconds(3));
    const bool recording = named(L"mt-screen.exe") && finishRecording();
    for (const auto& item : list) {
        if (equalsIgnoreCase(item.name, L"mt-core.exe") || equalsIgnoreCase(item.name, L"mt-worker.exe")) continue;
        const CloseRequest request{item.id};
        EnumWindows(closeWindow, reinterpret_cast<LPARAM>(&request));
    }
    for (int attempt = 0; attempt < (recording ? 1200 : 100); ++attempt) {
        list = left();
        if (list.empty()) return true;
        Sleep(150);
    }
    if (busy) for (const auto& item : list) *busy += (busy->empty() ? "" : ", ") + wideToUtf8(item.name).value_or("");
    return false;
}

void startCore(const std::filesystem::path& folder) {
    const auto program = L"\"" + (folder / L"mt-core.exe").native() + L"\"";
    ShellExecuteW(nullptr, nullptr, L"explorer.exe", program.c_str(), folder.c_str(), SW_SHOWNORMAL);
}

bool saveShortcut(const std::filesystem::path& folder) {
    Microsoft::WRL::ComPtr<IShellLinkW> link;
    Microsoft::WRL::ComPtr<IPersistFile> file;
    const auto target = shortcutFile();
    return !target.empty() && SUCCEEDED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&link))) &&
        SUCCEEDED(link->SetPath((folder / L"mt-core.exe").c_str())) && SUCCEEDED(link->SetWorkingDirectory(folder.c_str())) &&
        SUCCEEDED(link.As(&file)) && SUCCEEDED(file->Save(target.c_str(), TRUE));
}

void removeShortcut(const std::filesystem::path& folder) {
    Microsoft::WRL::ComPtr<IShellLinkW> link;
    Microsoft::WRL::ComPtr<IPersistFile> file;
    const auto target = shortcutFile();
    wchar_t path[MAX_PATH]{};
    if (target.empty() || FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&link))) || FAILED(link.As(&file)) ||
        FAILED(file->Load(target.c_str(), STGM_READ)) || FAILED(link->GetPath(path, MAX_PATH, nullptr, SLGP_RAWPATH))) return;
    file.Reset();
    link.Reset();
    if (inside(folder, path)) DeleteFileW(target.c_str());
}

bool registerProgram(const std::filesystem::path& folder, std::string_view version, std::uint64_t bytes, bool english) {
    const auto setup = L"\"" + (folder / L"setup" / L"mt-setup.exe").native() + L"\"";
    const auto text = [&](const wchar_t* name, const std::wstring& value) {
        return RegSetKeyValueW(HKEY_CURRENT_USER, uninstallKey, name, REG_SZ, value.c_str(), static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t))) == ERROR_SUCCESS;
    };
    const auto number = [&](const wchar_t* name, DWORD value) {
        return RegSetKeyValueW(HKEY_CURRENT_USER, uninstallKey, name, REG_DWORD, &value, sizeof(value)) == ERROR_SUCCESS;
    };
    return text(L"DisplayName", L"MultiTool") && text(L"DisplayVersion", utf8ToWide(version).value_or(L"")) && text(L"InstallLocation", folder.native()) &&
        text(L"DisplayIcon", (folder / L"mt-core.exe").native()) && text(L"UninstallString", setup + L" --uninstall") && text(L"ModifyPath", setup) &&
        text(L"QuietUninstallString", setup + L" --quiet --uninstall") && text(L"Comments", english ? L"Tray multitool" : L"Мультитул в трее") &&
        number(L"EstimatedSize", static_cast<DWORD>(std::min<std::uint64_t>(bytes / 1024, MAXDWORD))) && number(L"NoRepair", 1);
}

std::filesystem::path registeredFolder() { return registryText(uninstallKey, L"InstallLocation"); }

void unregisterProgram(const std::filesystem::path& folder) {
    if (samePath(registeredFolder(), folder)) RegDeleteTreeW(HKEY_CURRENT_USER, uninstallKey);
}

std::filesystem::path autostartFolder() {
    auto command = registryText(runKey, L"MultiTool");
    std::erase(command, L'"');
    const std::filesystem::path program = command;
    return equalsIgnoreCase(program.filename().native(), L"mt-core.exe") ? program.parent_path() : std::filesystem::path();
}

void removeAutostart(const std::filesystem::path& folder) {
    if (samePath(autostartFolder(), folder)) RegDeleteKeyValueW(HKEY_CURRENT_USER, runKey, L"MultiTool");
}

}
