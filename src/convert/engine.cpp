#include "engine.h"
#include "engines/engines.h"
#include "shared/settings.h"

#include <map>
#include <mutex>

namespace mt {
namespace {

std::filesystem::path executableTarget(const std::filesystem::path& path) {
    if (!isEnginePath(path.native())) return {};
    return localFinalPath(path);
}

std::vector<std::filesystem::path> candidates(std::wstring_view configured, bool firstOnly) {
    std::vector<std::filesystem::path> found;
    if (auto path = executableTarget(std::filesystem::path(configured)); !path.empty()) found.push_back(std::move(path));
    if (firstOnly && !found.empty()) return found;
    for (const auto& directory : pathDirectories()) {
        if (auto path = executableTarget(directory / L"ffmpeg.exe"); !path.empty()) found.push_back(std::move(path));
        if (firstOnly && !found.empty()) return found;
    }
    return found;
}

bool answersVersion(const std::filesystem::path& path) {
    static std::mutex mutex;
    static std::map<std::filesystem::path, bool> verified;
    const std::lock_guard lock(mutex);
    if (const auto known = verified.find(path); known != verified.end()) return known->second;
    bool answered = false;
    const auto result = convert::runEngine(path, {L"-version"}, {}, std::chrono::seconds(10),
        [&](std::string_view line) { answered = answered || line.starts_with("ffmpeg version "); });
    return verified[path] = answered && result.error.empty() && result.exitCode == 0;
}

}

std::filesystem::path findFfmpeg(std::wstring_view configured) {
    const auto found = candidates(configured, true);
    return found.empty() ? std::filesystem::path{} : found.front();
}

EngineChoice chooseFfmpeg(std::wstring_view configured) {
    const auto preferred = executableTarget(std::filesystem::path(configured));
    EngineChoice choice{{}, !configured.empty()};
    for (const auto& path : candidates(configured, false)) {
        if (!answersVersion(path)) continue;
        choice.path = path;
        choice.configuredRejected = !configured.empty() && path != preferred;
        break;
    }
    return choice;
}

}
