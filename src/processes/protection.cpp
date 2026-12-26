#include "protection.h"

#include "shared/paths.h"
#include "shared/strings.h"

#include <algorithm>
#include <array>
#include <filesystem>
#include <optional>

namespace mt::processes {
namespace {

bool within(const std::wstring& path, const std::wstring& folder) {
    return !folder.empty() && path.size() > folder.size() && path[folder.size()] == L'\\' && equalsIgnoreCase(std::wstring_view(path).substr(0, folder.size()), folder);
}

std::wstring real(const std::wstring& path) {
    const WinHandle file(CreateFileW(path.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr));
    std::wstring full(32768, L'\0');
    const auto size = file ? GetFinalPathNameByHandleW(file.get(), full.data(), static_cast<DWORD>(full.size()), FILE_NAME_NORMALIZED | VOLUME_NAME_DOS) : 0;
    if (!size || size >= full.size()) return path;
    full.resize(size);
    if (full.starts_with(L"\\\\?\\UNC\\")) return L"\\\\" + full.substr(8);
    return full.starts_with(L"\\\\?\\") ? full.substr(4) : full;
}

bool ownPath(const std::wstring& path) { return ownProgram(path, executableDir(), localDataDir()); }

std::optional<std::vector<BYTE>> ownerOf(HANDLE process) {
    HANDLE raw = nullptr;
    if (!OpenProcessToken(process, TOKEN_QUERY, &raw)) return std::nullopt;
    const WinHandle token(raw);
    DWORD size = 0;
    GetTokenInformation(token.get(), TokenUser, nullptr, 0, &size);
    std::vector<BYTE> data(size);
    if (!size || !GetTokenInformation(token.get(), TokenUser, data.data(), size, &size)) return std::nullopt;
    return data;
}

bool sameOwner(const std::vector<BYTE>& left, const std::vector<BYTE>& right) {
    return EqualSid(reinterpret_cast<const TOKEN_USER*>(left.data())->User.Sid, reinterpret_cast<const TOKEN_USER*>(right.data())->User.Sid);
}

bool pageOfOwnProgram(const Process& process, const std::map<DWORD, Process>& all) {
    if (!equalsIgnoreCase(process.name, L"msedgewebview2.exe")) return false;
    auto child = process;
    for (int depth = 0; depth < 8; ++depth) {
        const auto parent = all.find(child.parent);
        if (parent == all.end() || parent->second.created > child.created) return false;
        if (parent->second.id == GetCurrentProcessId()) return true;
        const WinHandle handle(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, parent->second.id));
        if (handle && ownPath(imagePath(handle.get()))) return true;
        child = parent->second;
    }
    return false;
}

}

bool ownProgram(const std::wstring& path, const std::filesystem::path& folder, const std::filesystem::path& data) {
    if (path.empty()) return false;
    for (const auto& text : {path, real(path)}) {
        const std::filesystem::path program(text);
        const auto name = program.filename().native();
        const bool ours = equalsIgnoreCase(name, L"mt.exe") || equalsIgnoreCase(std::wstring_view(name).substr(0, 3), L"mt-");
        for (const auto& home : {folder.native(), real(folder.native())})
            if ((ours && equalsIgnoreCase(program.parent_path().native(), home)) || within(text, home + L"\\engines")) return true;
        for (const auto& engines : {(data / L"engines").native(), real((data / L"engines").native())}) if (within(text, engines)) return true;
    }
    return false;
}

std::string protection(const Facts& facts, const std::wstring& windows) {
    static constexpr std::array ordinary{L"notepad.exe", L"write.exe", L"cmd.exe", L"powershell.exe", L"powershell_ise.exe", L"conhost.exe", L"mspaint.exe", L"dllhost.exe", L"prevhost.exe",
        L"wscript.exe", L"cscript.exe", L"rundll32.exe", L"charmap.exe", L"win32calc.exe", L"hh.exe", L"xcopy.exe", L"robocopy.exe"};
    if (facts.own) return "own";
    if (facts.id <= 4 || facts.critical) return "critical";
    if (facts.guarded) return "guarded";
    if (facts.service) return "service";
    const auto name = facts.path.substr(facts.path.find_last_of(L'\\') + 1);
    if (within(facts.path, windows)) {
        if (equalsIgnoreCase(name, L"explorer.exe")) return "explorer";
        if (std::ranges::none_of(ordinary, [&](const wchar_t* allowed) { return equalsIgnoreCase(name, allowed); })) return "system";
    }
    if (facts.stranger) return "stranger";
    if (facts.path.empty()) return "unseen";
    if (facts.elevated) return "elevated";
    return {};
}

std::string protection(const Facts& facts) {
    static const auto windows = [] {
        std::wstring text(MAX_PATH, L'\0');
        text.resize(GetSystemWindowsDirectoryW(text.data(), MAX_PATH));
        return text;
    }();
    return protection(facts, windows);
}

Facts factsOf(const Process& process, const std::map<DWORD, Process>& all, const Services& services) {
    Facts facts{process.id};
    const WinHandle handle(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, process.id));
    DWORD session = 0;
    ProcessIdToSessionId(GetCurrentProcessId(), &session);
    facts.stranger = process.session != session;
    facts.service = !services.known || services.names.contains(process.id);
    facts.own = process.id == GetCurrentProcessId();
    if (!handle || startOf(handle.get()) != process.created) return facts;
    facts.path = imagePath(handle.get());
    facts.own = facts.own || ownPath(facts.path) || pageOfOwnProgram(process, all);
    BOOL critical = FALSE;
    facts.critical = !IsProcessCritical(handle.get(), &critical) || critical;
    PROCESS_PROTECTION_LEVEL_INFORMATION level{PROTECTION_LEVEL_NONE};
    facts.guarded = GetProcessInformation(handle.get(), ProcessProtectionLevelInfo, &level, sizeof(level)) && level.ProtectionLevel != PROTECTION_LEVEL_NONE;
    static const auto me = ownerOf(GetCurrentProcess());
    if (const auto owner = ownerOf(handle.get()); owner && me && !sameOwner(*owner, *me)) facts.stranger = true;
    const WinHandle ending(OpenProcess(PROCESS_TERMINATE, FALSE, process.id));
    facts.elevated = !ending;
    return facts;
}

}
