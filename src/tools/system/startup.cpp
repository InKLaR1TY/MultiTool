#include "elevated.h"
#include "privileged.h"
#include "startup.h"

#include "shared/strings.h"

#include <shlobj.h>
#include <wrl/client.h>

#include <algorithm>
#include <optional>
#include <vector>

namespace mt::system {
namespace {

constexpr wchar_t runKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr StartupSource sources[] = {
    {"user", false, runKey, KEY_WOW64_64KEY, L"Run"},
    {"machine", true, runKey, KEY_WOW64_64KEY, L"Run"},
    {"machine32", true, runKey, KEY_WOW64_32KEY, L"Run32"},
    {"folder", false, nullptr, KEY_WOW64_64KEY, L"StartupFolder"},
    {"common", true, nullptr, KEY_WOW64_64KEY, L"StartupFolder"},
};

struct Key {
    HKEY value = nullptr;
    ~Key() { if (value) RegCloseKey(value); }
};

struct Item {
    std::wstring name, command, program;
};

HKEY rootOf(const StartupSource& source) { return source.machine ? HKEY_LOCAL_MACHINE : HKEY_CURRENT_USER; }

std::wstring approvedKey(const StartupSource& source) {
    return std::wstring(L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\StartupApproved\\") + source.approved;
}

bool present(const std::wstring& path) {
    if (path.starts_with(L"\\\\")) return false;
    const auto attributes = GetFileAttributesW(path.c_str());
    return attributes != INVALID_FILE_ATTRIBUTES && !(attributes & FILE_ATTRIBUTE_DIRECTORY);
}

std::wstring expanded(std::wstring_view text) {
    const std::wstring source(text);
    std::wstring full(32768, L'\0');
    const auto size = ExpandEnvironmentStringsW(source.c_str(), full.data(), static_cast<DWORD>(full.size()));
    if (!size || size > full.size()) return source;
    full.resize(size - 1);
    return full;
}

std::vector<Item> runItems(const StartupSource& source) {
    std::vector<Item> items;
    Key key;
    if (RegOpenKeyExW(rootOf(source), source.run, 0, KEY_QUERY_VALUE | source.view, &key.value) != ERROR_SUCCESS) return items;
    for (DWORD i = 0;; ++i) {
        std::wstring name(16384, L'\0'), data(32768, L'\0');
        auto nameSize = static_cast<DWORD>(name.size()), size = static_cast<DWORD>((data.size() - 1) * sizeof(wchar_t)), kind = DWORD{};
        const auto code = RegEnumValueW(key.value, i, name.data(), &nameSize, nullptr, &kind, reinterpret_cast<BYTE*>(data.data()), &size);
        if (code == ERROR_NO_MORE_ITEMS) return items;
        if (code == ERROR_MORE_DATA) continue;
        if (code != ERROR_SUCCESS) return items;
        name.resize(nameSize);
        data.resize(wcsnlen(data.c_str(), size / sizeof(wchar_t)));
        if (name.empty() || data.empty() || (kind != REG_SZ && kind != REG_EXPAND_SZ)) continue;
        items.push_back({name, data, programOf(data, present)});
    }
}

std::wstring shortcutTarget(const std::filesystem::path& file) {
    Microsoft::WRL::ComPtr<IShellLinkW> link;
    Microsoft::WRL::ComPtr<IPersistFile> stored;
    wchar_t path[MAX_PATH]{};
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&link))) || FAILED(link.As(&stored)) ||
        FAILED(stored->Load(file.c_str(), STGM_READ | STGM_SHARE_DENY_NONE)) || FAILED(link->GetPath(path, MAX_PATH, nullptr, 0))) return {};
    return expanded(path);
}

std::vector<Item> folderItems(const StartupSource& source) {
    PWSTR raw = nullptr;
    const auto result = SHGetKnownFolderPath(source.machine ? FOLDERID_CommonStartup : FOLDERID_Startup, KF_FLAG_DONT_VERIFY, nullptr, &raw);
    const std::filesystem::path folder = SUCCEEDED(result) ? raw : L"";
    CoTaskMemFree(raw);
    std::vector<Item> items;
    std::error_code error;
    if (folder.empty()) return items;
    for (const auto& entry : std::filesystem::directory_iterator(folder, error)) {
        const auto attributes = GetFileAttributesW(entry.path().c_str());
        if (attributes == INVALID_FILE_ATTRIBUTES || (attributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_HIDDEN))) continue;
        const bool shortcut = equalsIgnoreCase(entry.path().extension().native(), L".lnk");
        items.push_back({entry.path().filename().native(), entry.path().native(), shortcut ? shortcutTarget(entry.path()) : entry.path().native()});
    }
    return items;
}

std::vector<Item> itemsOf(const StartupSource& source) { return source.run ? runItems(source) : folderItems(source); }

bool enabledIn(const StartupSource& source, const std::wstring& name) {
    std::array<std::uint8_t, 64> data{};
    auto size = static_cast<DWORD>(data.size());
    if (RegGetValueW(rootOf(source), approvedKey(source).c_str(), name.c_str(), RRF_RT_REG_BINARY | RRF_SUBKEY_WOW6464KEY, nullptr, data.data(), &size) != ERROR_SUCCESS) return true;
    return startupEnabled({data.data(), size});
}

Json list() {
    Json::Array all;
    for (const auto& source : sources) for (const auto& item : itemsOf(source)) {
        const bool known = !item.program.empty(), network = item.program.starts_with(L"\\\\");
        all.emplace_back(Json::Object{{"source", source.id}, {"machine", source.machine}, {"name", narrow(item.name)}, {"command", narrow(item.command)}, {"program", narrow(item.program)},
            {"title", network ? std::string() : programTitle(item.program)}, {"missing", known && !network && !present(item.program)}, {"enabled", enabledIn(source, item.name)}});
    }
    return Json::Object{{"items", std::move(all)}};
}

struct Switch {
    const StartupSource& source;
    std::wstring name;
    bool enabled;
};

Switch checkedSwitch(const Json& input) {
    onlyFields(input, {"source", "name", "enabled"});
    if (!input["enabled"].isBool()) throw web::ToolError("tools.error.input");
    Switch result{startupSource(input["source"].asString()), textOf(input, "name", 16383), input["enabled"].asBool()};
    const auto items = itemsOf(result.source);
    if (std::ranges::find(items, result.name, &Item::name) == items.end()) throw web::ToolError("startup.gone");
    return result;
}

void store(const Switch& wanted) {
    FILETIME time{};
    GetSystemTimeAsFileTime(&time);
    const auto data = startupApproval(wanted.enabled, time);
    Key key;
    auto code = RegCreateKeyExW(rootOf(wanted.source), approvedKey(wanted.source).c_str(), 0, nullptr, 0, KEY_SET_VALUE | KEY_WOW64_64KEY, nullptr, &key.value, nullptr);
    if (code == ERROR_SUCCESS) code = RegSetValueExW(key.value, wanted.name.c_str(), 0, REG_BINARY, data.data(), static_cast<DWORD>(data.size()));
    if (code != ERROR_SUCCESS) failWindows("startup.registry", static_cast<DWORD>(code));
}

}

std::span<const StartupSource> startupSources() { return sources; }

const StartupSource& startupSource(std::string_view id) {
    const auto found = std::ranges::find(sources, id, &StartupSource::id);
    if (found == std::end(sources)) throw web::ToolError("tools.error.input");
    return *found;
}

bool startupEnabled(std::span<const std::uint8_t> approval) { return approval.empty() || !(approval[0] & 1); }

std::array<std::uint8_t, 12> startupApproval(bool enabled, FILETIME time) {
    std::array<std::uint8_t, 12> data{static_cast<std::uint8_t>(enabled ? 2 : 3)};
    if (!enabled) memcpy(data.data() + 4, &time, sizeof(time));
    return data;
}

std::wstring programOf(std::wstring_view command, const std::function<bool(const std::wstring&)>& exists) {
    const auto full = expanded(command);
    const auto start = full.find_first_not_of(L" \t");
    if (start == full.npos) return {};
    if (full[start] == L'"') return full.substr(start + 1, full.find(L'"', start + 1) - start - 1);
    for (auto end = full.find(L' ', start);; end = full.find(L' ', end + 1)) {
        const auto path = full.substr(start, end == full.npos ? end : end - start);
        for (const auto& name : {path, path + L".exe"}) if (std::filesystem::path(name).is_absolute() && exists(name)) return name;
        if (end == full.npos) break;
    }
    const auto first = full.substr(start, full.find(L' ', start) - start);
    if (std::filesystem::path(first).is_absolute()) {
        const auto lowered = lower(full);
        const auto end = lowered.find(L".exe", start);
        return end == lowered.npos ? first : full.substr(start, end + 4 - start);
    }
    wchar_t found[MAX_PATH]{};
    return SearchPathW(nullptr, first.c_str(), L".exe", MAX_PATH, found, nullptr) ? found : std::wstring();
}

Json switchMachineStartup(const Json& input) {
    const auto wanted = checkedSwitch(input);
    if (!wanted.source.machine) throw web::ToolError("tools.error.input");
    store(wanted);
    return Json::Object{};
}

void addStartup(web::Module& module) {
    module.operations["system.startup.list"] = [](const Json&, web::Call&) { return list(); };
    module.operations["system.startup.switch"] = [](const Json& input, web::Call& call) {
        const auto wanted = checkedSwitch(input);
        if (wanted.source.machine) settle([&] { elevate(call.window, "system.startup.switch", input); }, [&] { return enabledIn(wanted.source, wanted.name) == wanted.enabled; });
        else store(wanted);
        return list();
    };
}

}
