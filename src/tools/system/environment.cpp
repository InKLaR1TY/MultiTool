#include "elevated.h"
#include "environment.h"
#include "privileged.h"

#include "shared/paths.h"
#include "shared/strings.h"

#include <dpapi.h>

#include <algorithm>
#include <array>
#include <vector>

namespace mt::system {
namespace {

constexpr wchar_t userKey[] = L"Environment";
constexpr wchar_t machineKey[] = L"SYSTEM\\CurrentControlSet\\Control\\Session Manager\\Environment";
constexpr std::size_t nameLimit = 255, valueLimit = 32767, journalLimit = 50;
constexpr std::array keptNames{L"Path", L"PATHEXT", L"ComSpec", L"windir", L"SystemRoot", L"OS", L"TEMP", L"TMP", L"USERNAME", L"PSModulePath",
    L"DriverData", L"NUMBER_OF_PROCESSORS", L"PROCESSOR_ARCHITECTURE", L"PROCESSOR_IDENTIFIER", L"PROCESSOR_LEVEL", L"PROCESSOR_REVISION"};

struct RegKey {
    HKEY value = nullptr;
    RegKey(bool machine, REGSAM access) {
        const auto code = RegOpenKeyExW(machine ? HKEY_LOCAL_MACHINE : HKEY_CURRENT_USER, machine ? machineKey : userKey, 0, access | KEY_WOW64_64KEY, &value);
        if (code != ERROR_SUCCESS) failWindows("environment.registry", static_cast<DWORD>(code));
    }
    ~RegKey() { if (value) RegCloseKey(value); }
    RegKey(const RegKey&) = delete;
    RegKey& operator=(const RegKey&) = delete;
};

std::filesystem::path journalFile() { return dataDir() / L"undo" / L"environment.bin"; }

std::string kindName(DWORD kind) { return kind == REG_EXPAND_SZ ? "expand" : "text"; }

struct Stored {
    Json value;
    DWORD kind = REG_SZ;
};

Stored stored(HKEY key, const std::wstring& name) {
    DWORD kind = 0, size = 0;
    const auto code = RegQueryValueExW(key, name.c_str(), nullptr, &kind, nullptr, &size);
    if (code == ERROR_FILE_NOT_FOUND) return {};
    if (code != ERROR_SUCCESS || (kind != REG_SZ && kind != REG_EXPAND_SZ)) failWindows("environment.registry", static_cast<DWORD>(code));
    std::wstring text(size / sizeof(wchar_t) + 1, L'\0');
    size = static_cast<DWORD>(text.size() * sizeof(wchar_t));
    if (const auto read = RegQueryValueExW(key, name.c_str(), nullptr, &kind, reinterpret_cast<BYTE*>(text.data()), &size); read != ERROR_SUCCESS) failWindows("environment.registry", static_cast<DWORD>(read));
    text.resize(wcsnlen(text.c_str(), size / sizeof(wchar_t)));
    return {narrow(text), kind};
}

void store(bool machine, const VariableChange& change) {
    const RegKey key(machine, KEY_QUERY_VALUE | KEY_SET_VALUE);
    if (stored(key.value, change.name).value != change.before) throw web::ToolError("environment.changed");
    LSTATUS code = ERROR_SUCCESS;
    if (change.value.isNull()) code = RegDeleteValueW(key.value, change.name.c_str());
    else {
        const auto text = wide(change.value.asString());
        code = RegSetValueExW(key.value, change.name.c_str(), 0, change.kind, reinterpret_cast<const BYTE*>(text.c_str()), static_cast<DWORD>((text.size() + 1) * sizeof(wchar_t)));
    }
    if (code != ERROR_SUCCESS) failWindows("environment.registry", static_cast<DWORD>(code));
}

Json variables(bool machine) {
    const RegKey key(machine, KEY_QUERY_VALUE);
    Json::Array items;
    for (DWORD i = 0;; ++i) {
        wchar_t name[16384];
        DWORD size = static_cast<DWORD>(std::size(name)), kind = 0;
        const auto code = RegEnumValueW(key.value, i, name, &size, nullptr, &kind, nullptr, nullptr);
        if (code == ERROR_NO_MORE_ITEMS) return items;
        if (code != ERROR_SUCCESS) failWindows("environment.registry", static_cast<DWORD>(code));
        if (!size || (kind != REG_SZ && kind != REG_EXPAND_SZ)) continue;
        items.emplace_back(Json::Object{{"name", narrow({name, size})}, {"value", stored(key.value, {name, size}).value}, {"kind", kindName(kind)}});
    }
}

void announce() {
    DWORD_PTR answer = 0;
    SendMessageTimeoutW(HWND_BROADCAST, WM_SETTINGCHANGE, 0, reinterpret_cast<LPARAM>(L"Environment"), SMTO_ABORTIFHUNG, 1000, &answer);
}

Json lastChange() {
    const auto journal = readJournal(journalFile());
    return journal.asArray().empty() ? Json() : journal.asArray().back();
}

Json state() { return Json::Object{{"user", variables(false)}, {"machine", variables(true)}, {"last", lastChange()}}; }

bool machineScope(const Json& input) {
    const auto& scope = input["scope"].asString();
    if (scope != "user" && scope != "machine") throw web::ToolError("tools.error.input");
    return scope == "machine";
}

Json changeFields(const Json& input) { return Json::Object{{"name", input["name"]}, {"before", input["before"]}, {"value", input["value"]}, {"kind", input["kind"]}}; }

void apply(bool machine, const Json& fields, HWND owner) {
    const auto change = checkedChange(fields, machine);
    if (machine) settle([&] { elevate(owner, "system.environment.write", fields); }, [&] {
        const RegKey key(true, KEY_QUERY_VALUE);
        const auto now = stored(key.value, change.name);
        return now.value == change.value && (now.value.isNull() || now.kind == change.kind);
    });
    else store(false, change);
}

std::int64_t now() {
    FILETIME time{};
    GetSystemTimeAsFileTime(&time);
    return static_cast<std::int64_t>((static_cast<std::uint64_t>(time.dwHighDateTime) << 32 | time.dwLowDateTime) / 10000 - 11644473600000ULL);
}

Json change(const Json& input, web::Call& call) {
    onlyFields(input, {"scope", "name", "before", "value", "kind"});
    const bool machine = machineScope(input);
    const auto fields = changeFields(input);
    const auto wanted = checkedChange(fields, machine);
    Stored old;
    {
        const RegKey key(machine, KEY_QUERY_VALUE);
        old = stored(key.value, wanted.name);
    }
    if (old.value != wanted.before) throw web::ToolError("environment.changed");
    remember(journalFile(), Json::Object{{"scope", input["scope"]}, {"name", input["name"]}, {"before", input["before"]}, {"before_kind", kindName(old.kind)},
        {"after", input["value"]}, {"time", now()}});
    try {
        apply(machine, fields, call.window);
    } catch (...) {
        forgetLast(journalFile());
        throw;
    }
    announce();
    return state();
}

Json undo(const Json&, web::Call& call) {
    const auto last = lastChange();
    if (last.isNull()) throw web::ToolError("environment.no_undo");
    apply(machineScope(last), Json::Object{{"name", last["name"]}, {"before", last["after"]}, {"value", last["before"]}, {"kind", last["before_kind"]}}, call.window);
    forgetLast(journalFile());
    announce();
    return state();
}

}

VariableChange checkedChange(const Json& input, bool machine) {
    onlyFields(input, {"name", "before", "value", "kind"});
    VariableChange change{textOf(input, "name", nameLimit), input["before"], input["value"], input["kind"].asString() == "expand" ? static_cast<DWORD>(REG_EXPAND_SZ) : static_cast<DWORD>(REG_SZ)};
    if (change.name.find(L'=') != change.name.npos || iswspace(change.name.front()) || iswspace(change.name.back()) ||
        std::ranges::any_of(change.name, [](wchar_t c) { return c < 32; })) throw web::ToolError("environment.name");
    if (input["kind"].asString() != "expand" && input["kind"].asString() != "text") throw web::ToolError("tools.error.input");
    for (const auto* side : {&change.before, &change.value}) {
        if (!side->isNull() && !side->isString()) throw web::ToolError("tools.error.input");
        const auto text = wide(side->asString());
        if (text.find(L'\0') != text.npos) throw web::ToolError("tools.error.input");
        if (text.size() > valueLimit) throw web::ToolError("environment.long");
    }
    const bool gone = change.value.asString().empty();
    const bool kept = std::ranges::any_of(keptNames, [&](const wchar_t* name) { return equalsIgnoreCase(name, change.name); });
    if (machine && gone && kept) throw web::ToolError("environment.kept");
    return change;
}

Json readJournal(const std::filesystem::path& file) {
    auto bytes = readFile(file);
    if (!bytes || bytes->empty()) return Json::Array{};
    DATA_BLOB sealed{static_cast<DWORD>(bytes->size()), reinterpret_cast<BYTE*>(bytes->data())}, open{};
    if (!CryptUnprotectData(&sealed, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &open)) return Json::Array{};
    auto entries = parseJson({reinterpret_cast<const char*>(open.pbData), open.cbData});
    SecureZeroMemory(open.pbData, open.cbData);
    LocalFree(open.pbData);
    return entries && entries->isArray() ? std::move(*entries) : Json(Json::Array{});
}

void writeJournal(const std::filesystem::path& file, const Json& entries) {
    auto text = dumpJson(entries);
    DATA_BLOB open{static_cast<DWORD>(text.size()), reinterpret_cast<BYTE*>(text.data())}, sealed{};
    const bool done = CryptProtectData(&open, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &sealed) != 0;
    SecureZeroMemory(text.data(), text.size());
    if (!done) failWindows("environment.journal");
    const std::string bytes(reinterpret_cast<const char*>(sealed.pbData), sealed.cbData);
    LocalFree(sealed.pbData);
    if (!writeFileAtomic(file, bytes)) throw web::ToolError("environment.journal");
}

void remember(const std::filesystem::path& file, Json entry) {
    auto entries = readJournal(file);
    auto& list = entries.asArray();
    list.push_back(std::move(entry));
    if (list.size() > journalLimit) list.erase(list.begin(), list.end() - journalLimit);
    writeJournal(file, entries);
}

bool forgetLast(const std::filesystem::path& file) {
    auto entries = readJournal(file);
    if (entries.asArray().empty()) return false;
    entries.asArray().pop_back();
    writeJournal(file, entries);
    return true;
}

std::string folderState(const std::wstring& path) {
    wchar_t text[32768]{};
    const auto size = ExpandEnvironmentStringsW(path.c_str(), text, static_cast<DWORD>(std::size(text)));
    std::wstring full = size && size <= std::size(text) ? text : path;
    std::erase(full, L'"');
    if (full.empty() || full.starts_with(L"\\\\") || full.find(L'%') != full.npos) return "unknown";
    if (GetDriveTypeW((std::filesystem::path(full).root_name().native() + L"\\").c_str()) == DRIVE_REMOTE) return "unknown";
    const auto attributes = GetFileAttributesW(full.c_str());
    return attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY) ? "found" : "missing";
}

Json writeMachineVariable(const Json& input) {
    store(true, checkedChange(input, true));
    return Json::Object{};
}

void addEnvironment(web::Module& module) {
    auto& operations = module.operations;
    operations["system.environment.read"] = [](const Json&, web::Call&) { return state(); };
    operations["system.environment.change"] = change;
    operations["system.environment.undo"] = undo;
    operations["system.environment.folders"] = [](const Json& input, web::Call& call) -> Json {
        if (!input["paths"].isArray() || input["paths"].asArray().size() > 5000) throw web::ToolError("tools.error.input");
        Json::Array states;
        for (const auto& path : input["paths"].asArray()) {
            web::stopIfAsked(call);
            states.emplace_back(folderState(wide(path.asString())));
        }
        return Json::Object{{"states", std::move(states)}};
    };
}

}
