#pragma once

#include "engine_run.h"
#include "shared/actions.h"

#include <cstdint>
#include <map>
#include <optional>

namespace mt {

struct EngineInfo {
    std::string id, name, kind, version, url, sha256, license, archive;
    std::optional<std::uint64_t> sizeBytes;
    std::filesystem::path file;
    std::wstring pathName;
    std::vector<std::wstring> known;
    std::optional<std::vector<std::wstring>> versionArgs;
    std::string versionPrefix;
};

enum class EngineState { Missing, Ready, Broken };

struct EngineStatus {
    std::string id;
    EngineState state = EngineState::Missing;
    std::filesystem::path path;
    std::string version, source;
    bool configuredRejected = false;
};

using EngineSet = std::map<std::string, std::filesystem::path, std::less<>>;

struct EngineSearch {
    std::filesystem::path configured;
    std::filesystem::path packRoot;
    std::optional<std::wstring> pathVariable;
    bool knownFolders = true;
    bool trustPack = false;
};

std::optional<std::vector<EngineInfo>> loadEngines(std::string_view json, std::string* error = nullptr);
const std::vector<EngineInfo>& engineRegistry();
const EngineInfo* findEngineInfo(std::string_view id);
std::string engineName(std::string_view id);

std::filesystem::path enginePackRoot();
std::filesystem::path packRootFor(const EngineInfo& info);
std::filesystem::path enginePackFolder(const EngineInfo& info, const std::filesystem::path& root);
std::filesystem::path localFinalPath(const std::filesystem::path& path);
std::vector<std::filesystem::path> pathDirectories(const std::optional<std::wstring>& value = std::nullopt);
std::vector<std::filesystem::path> expandKnownFolder(std::wstring_view pattern);
std::optional<std::string> probeVersion(const EngineInfo& info, const std::filesystem::path& path);

EngineStatus findEngine(const EngineInfo& info, const EngineSearch& search);
EngineStatus findEngine(std::string_view id);
EngineSet availableEngines(const std::vector<std::string>& ids);

}
