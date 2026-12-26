#include "engine_access.h"

#include "engines/engine_run.h"
#include "shared/paths.h"
#include "shared/strings.h"
#include "shared/temp_marker.h"

#include <algorithm>
#include <objbase.h>

namespace mt::setup {
namespace {

struct ReportFolder {
    std::filesystem::path path;
    TempMarker marker;
    ~ReportFolder() {
        std::error_code error;
        if (!path.empty()) std::filesystem::remove_all(path, error);
        if (!error) marker.release();
    }
};

}

const EngineInfo* optionalEngine(std::string_view id, const ModuleCatalog& catalog) {
    for (const auto& group : catalog.groups) for (const auto& item : group.items)
        if (std::ranges::find(item.optional, id) != item.optional.end()) return findEngineInfo(id);
    return nullptr;
}

Json optionalEngineState(const EngineInfo& info) {
    const auto begin = info.url.find("://");
    const auto host = begin == info.url.npos ? std::string{} : info.url.substr(begin + 3, info.url.find('/', begin + 3) - (begin + 3));
    std::error_code error;
    const bool managed = std::filesystem::is_regular_file(enginePackFolder(info, enginePackRoot()) / info.file, error);
    return Json::Object{{"id", info.id}, {"name", info.name}, {"size", info.sizeBytes.value_or(0)}, {"host", host},
        {"managed", managed}, {"installed", findEngine(info.id).state == EngineState::Ready}};
}

std::filesystem::path engineSetupProgram() {
    const auto bin = executableDir();
    const auto installed = bin / L"setup" / L"mt-setup.exe";
    std::error_code error;
    return std::filesystem::is_regular_file(installed, error) ? installed : bin / L"mt-setup.exe";
}

Json changeOptionalEngine(std::string_view id, bool remove, std::stop_token stop, const std::function<void(Json)>& progress) {
    const auto fail = [](std::string_view key) { return Json::Object{{"ok", false}, {"error", key}}; };
    const auto catalog = loadModules(assetsDir());
    const auto* info = catalog ? optionalEngine(id, *catalog) : nullptr;
    if (!info) return fail("setup.error.engine");
    std::error_code error;
    if (!std::filesystem::is_regular_file(engineSetupProgram(), error)) return fail("setup.error.no_package");
    GUID guid{};
    wchar_t name[40]{};
    if (FAILED(CoCreateGuid(&guid)) || !StringFromGUID2(guid, name, static_cast<int>(std::size(name)))) return fail("setup.error.write");
    const auto root = enginePackRoot();
    std::filesystem::create_directories(root, error);
    if (error) return fail("setup.error.write");
    const auto directory = root / (std::wstring(L".mt-fetch-") + name);
    if (!std::filesystem::create_directory(directory, error)) return fail("setup.error.write");
    const ReportFolder cleanup{directory, TempMarker(directory)};
    const auto report = directory / L"report.json";
    const auto done = runEngine(engineSetupProgram(), {L"--quiet", remove ? L"--remove-engine" : L"--fetch-engine",
        utf8ToWide(info->id).value(), L"--report", report.native()}, stop, std::chrono::minutes(10),
        [&](std::string_view line) {
            if (!progress) return;
            const auto json = parseJson(line);
            if (json && (*json)["percent"].isInt()) progress(*json);
        }, EnginePriority::Normal, {}, 8192, EngineSigns::AnyWork);
    if (done.cancelled) return fail("tools.error.cancelled");
    if (!done.error.empty()) return fail("setup.error.unexpected");
    const auto bytes = readFile(report);
    const auto response = bytes ? parseJson(*bytes) : std::nullopt;
    if (!response || !(*response)["ok"].isBool() || (*response)["ok"].asBool() != (done.exitCode == 0)) return fail("setup.error.unexpected");
    return *response;
}

}
