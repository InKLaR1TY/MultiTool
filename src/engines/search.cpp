#include "engines.h"
#include "shared/paths.h"
#include "shared/settings.h"
#include "shared/strings.h"
#include "shared/win_handle.h"

#include <algorithm>
#include <mutex>

namespace mt {
namespace {

constexpr std::size_t knownMatchLimit = 64;

struct Candidate {
    std::filesystem::path path;
    std::string source;
};

std::wstring folderName(std::string_view text) {
    std::wstring name;
    for (const char ch : text) {
        const bool plain = (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') ||
            ch == '.' || ch == '-' || ch == '_';
        name += plain ? static_cast<wchar_t>(ch) : L'_';
    }
    if (name.empty() || std::ranges::all_of(name, [](wchar_t ch) { return ch == L'.'; })) name = L"_";
    return name;
}

std::wstring lowerExtension(const std::filesystem::path& path) {
    auto extension = path.extension().native();
    std::ranges::transform(extension, extension.begin(), [](wchar_t ch) {
        return ch >= L'A' && ch <= L'Z' ? static_cast<wchar_t>(ch - L'A' + L'a') : ch;
    });
    return extension;
}

std::wstring expectedExtension(const EngineInfo& info) {
    if (!info.file.empty()) return lowerExtension(info.file);
    if (!info.pathName.empty()) return lowerExtension(std::filesystem::path(info.pathName));
    return {};
}

std::optional<std::wstring> environmentValue(const wchar_t* name) {
    const DWORD size = GetEnvironmentVariableW(name, nullptr, 0);
    if (!size) return std::nullopt;
    std::wstring value(size, L'\0');
    const DWORD length = GetEnvironmentVariableW(name, value.data(), size);
    if (!length || length >= size) return std::nullopt;
    value.resize(length);
    return value;
}

std::optional<std::wstring> expandEnvironment(std::wstring_view text) {
    const std::wstring source(text);
    const DWORD size = ExpandEnvironmentStringsW(source.c_str(), nullptr, 0);
    if (!size) return std::nullopt;
    std::wstring value(size, L'\0');
    const DWORD length = ExpandEnvironmentStringsW(source.c_str(), value.data(), size);
    if (!length || length > size) return std::nullopt;
    value.resize(length - 1);
    if (value.find(L'%') != std::wstring::npos) return std::nullopt;
    return value;
}

std::vector<std::filesystem::path> matchingEntries(const std::filesystem::path& directory, const std::wstring& pattern, bool folders) {
    std::vector<std::filesystem::path> found;
    WIN32_FIND_DATAW data{};
    const auto query = (directory / pattern).native();
    const HANDLE search = FindFirstFileExW(query.c_str(), FindExInfoBasic, &data, FindExSearchNameMatch, nullptr, 0);
    if (search == INVALID_HANDLE_VALUE) return found;
    do {
        const std::wstring_view name(data.cFileName);
        if (name == L"." || name == L"..") continue;
        if ((data.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0) continue;
        if (folders != ((data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0)) continue;
        found.push_back(directory / name);
    } while (found.size() < knownMatchLimit && FindNextFileW(search, &data));
    FindClose(search);
    std::ranges::sort(found, std::greater<>());
    return found;
}

std::optional<std::string> versionToken(std::string_view line, std::string_view prefix) {
    const auto at = line.find(prefix);
    if (at == std::string_view::npos) return std::nullopt;
    line.remove_prefix(at + prefix.size());
    const auto digit = line.find_first_of("0123456789");
    if (digit == std::string_view::npos) return std::string{};
    line.remove_prefix(digit);
    const auto end = std::ranges::find_if(line, [](char ch) {
        return !((ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
            ch == '.' || ch == '-' || ch == '_');
    });
    return std::string(line.begin(), end);
}

}

std::filesystem::path enginePackRoot() {
    return localDataDir() / L"engines";
}

std::filesystem::path enginePackFolder(const EngineInfo& info, const std::filesystem::path& root) {
    return root / folderName(info.id) / folderName(info.version);
}

std::filesystem::path localFinalPath(const std::filesystem::path& path) {
    if (path.empty() || !isLocalPath(path.native())) return {};
    const WinHandle file(CreateFileW(path.c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
    if (!file) return {};
    const DWORD size = GetFinalPathNameByHandleW(file.get(), nullptr, 0, FILE_NAME_NORMALIZED);
    if (!size) return {};
    std::wstring real(size, L'\0');
    const DWORD length = GetFinalPathNameByHandleW(file.get(), real.data(), size, FILE_NAME_NORMALIZED);
    if (!length || length >= size) return {};
    real.resize(length);
    if (real.starts_with(L"\\\\?\\UNC\\")) real.replace(0, 8, L"\\\\");
    else if (real.starts_with(L"\\\\?\\")) real.erase(0, 4);
    return isLocalPath(real) ? std::filesystem::path(real) : std::filesystem::path{};
}

std::vector<std::filesystem::path> pathDirectories(const std::optional<std::wstring>& value) {
    std::vector<std::filesystem::path> directories;
    const auto variable = value ? value : environmentValue(L"PATH");
    if (!variable) return directories;
    std::wstring_view remaining(*variable);
    for (;;) {
        const auto split = remaining.find(L';');
        auto entry = remaining.substr(0, split);
        if (entry.size() >= 2 && entry.front() == L'"' && entry.back() == L'"') {
            entry.remove_prefix(1);
            entry.remove_suffix(1);
        }
        const auto directory = std::filesystem::path(entry);
        if (directory.is_absolute()) directories.push_back(directory);
        if (split == std::wstring_view::npos) return directories;
        remaining.remove_prefix(split + 1);
    }
}

std::vector<std::filesystem::path> expandKnownFolder(std::wstring_view pattern) {
    const auto expanded = expandEnvironment(pattern);
    if (!expanded) return {};
    const std::filesystem::path full(*expanded);
    if (!full.is_absolute() || !full.has_filename()) return {};
    std::vector<std::filesystem::path> current{full.root_path()};
    const auto relative = full.relative_path();
    const std::vector<std::filesystem::path> parts(relative.begin(), relative.end());
    for (std::size_t index = 0; index < parts.size(); ++index) {
        const auto& part = parts[index].native();
        if (part.empty()) continue;
        if (part == L"..") return {};
        const bool last = index + 1 == parts.size();
        std::vector<std::filesystem::path> next;
        for (const auto& directory : current) {
            if (part.find_first_of(L"*?") == std::wstring::npos) {
                next.push_back(directory / part);
                continue;
            }
            for (auto& match : matchingEntries(directory, part, !last)) {
                if (next.size() >= knownMatchLimit) break;
                next.push_back(std::move(match));
            }
        }
        current = std::move(next);
        if (current.empty()) return {};
    }
    return current;
}

std::optional<std::string> probeVersion(const EngineInfo& info, const std::filesystem::path& path) {
    if (!info.versionArgs) return std::string{};
    static std::mutex mutex;
    static std::map<std::pair<std::string, std::filesystem::path>, std::optional<std::string>> verified;
    const std::lock_guard lock(mutex);
    const auto key = std::pair{info.id, path};
    if (const auto known = verified.find(key); known != verified.end()) return known->second;
    std::optional<std::string> version;
    const auto result = runEngine(path, *info.versionArgs, {}, std::chrono::seconds(10), [&](std::string_view line) {
        if (!version) version = versionToken(line, info.versionPrefix);
    });
    if (!result.error.empty() || result.cancelled || result.exitCode != 0) version.reset();
    return verified[key] = version;
}

EngineStatus findEngine(const EngineInfo& info, const EngineSearch& search) {
    EngineStatus status{info.id};
    if (info.file.empty() && !search.packRoot.empty()) {
        std::error_code error;
        const auto folder = enginePackFolder(info, search.packRoot);
        if (search.configured.empty() && std::filesystem::is_directory(folder, error)) {
            status.state = EngineState::Ready;
            status.path = folder;
            status.version = info.version;
            status.source = "pack";
            return status;
        }
    }

    std::vector<Candidate> candidates;
    if (!search.configured.empty()) candidates.push_back({search.configured, "configured"});
    if (!info.file.empty() && !search.packRoot.empty())
        candidates.push_back({enginePackFolder(info, search.packRoot) / info.file, "pack"});
    if (search.knownFolders) {
        for (const auto& pattern : info.known) {
            for (auto& path : expandKnownFolder(pattern)) candidates.push_back({std::move(path), "known"});
        }
    }
    if (!info.pathName.empty()) {
        for (const auto& directory : pathDirectories(search.pathVariable))
            candidates.push_back({directory / info.pathName, "path"});
    }

    const auto extension = expectedExtension(info);
    std::filesystem::path broken;
    for (const auto& candidate : candidates) {
        const auto path = localFinalPath(candidate.path);
        if (path.empty() || (!extension.empty() && lowerExtension(path) != extension)) continue;
        const auto version = search.trustPack && candidate.source == "pack" ? std::optional<std::string>(std::string{}) : probeVersion(info, path);
        if (!version) {
            if (broken.empty()) broken = path;
            continue;
        }
        status.state = EngineState::Ready;
        status.path = path;
        status.version = version->empty() && candidate.source == "pack" ? info.version : *version;
        status.source = candidate.source;
        status.configuredRejected = !search.configured.empty() && candidate.source != "configured";
        return status;
    }
    status.state = broken.empty() ? EngineState::Missing : EngineState::Broken;
    status.path = broken;
    status.configuredRejected = !search.configured.empty();
    return status;
}

std::filesystem::path packRootFor(const EngineInfo& info) {
    const auto shipped = executableDir() / L"engines";
    std::error_code error;
    return std::filesystem::is_directory(enginePackFolder(info, shipped), error) ? shipped : enginePackRoot();
}

EngineStatus findEngine(std::string_view id) {
    const auto* info = findEngineInfo(id);
    if (!info) return EngineStatus{std::string(id)};
    try {
        const auto settings = Settings::load();
        const auto configured = utf8ToWide(settings.root["engines"][id].asString()).value_or(L"");
        const auto root = packRootFor(*info);
        return findEngine(*info, EngineSearch{configured, root, std::nullopt, true, root != enginePackRoot()});
    } catch (const std::exception&) {
        return EngineStatus{std::string(id)};
    }
}

EngineSet availableEngines(const std::vector<std::string>& ids) {
    EngineSet engines;
    for (const auto& id : ids) {
        if (engines.contains(id)) continue;
        auto status = findEngine(id);
        if (status.state == EngineState::Ready) engines.emplace(id, std::move(status.path));
    }
    return engines;
}

}
