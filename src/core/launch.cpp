#include "launch.h"

#include "paths.h"
#include "process_launch.h"
#include "strings.h"
#include "win_error.h"

#include <objbase.h>

namespace mt::core {
namespace {

std::filesystem::path stage(const Json& value, std::string* error) {
    GUID guid{};
    const auto created = CoCreateGuid(&guid);
    if (FAILED(created)) {
        reportWinError(error, "file.job_id", static_cast<DWORD>(created));
        return {};
    }
    wchar_t id[40]{};
    StringFromGUID2(guid, id, static_cast<int>(std::size(id)));
    auto path = dataDir() / L"jobs" / (std::wstring(id) + L".json");
    if (!writeFileAtomic(path, dumpJson(value), error)) return {};
    return path;
}

}

WinHandle launchPalette(const PaletteRequest& request, std::string* error) {
    const auto style = request.style == "list" ? L"list" : request.style == "grid" ? L"grid" : L"radial";
    std::vector<std::wstring> args{
        L"--style", style, L"--trigger", request.prewarm ? L"hold" : L"click", L"--x", std::to_wstring(request.point.x),
        L"--y", std::to_wstring(request.point.y), L"--window", std::to_wstring(reinterpret_cast<std::uintptr_t>(request.target))
    };
    if (request.prewarm) args.emplace_back(L"--prewarm");
    if (request.tray) args.insert(args.end(), {L"--menu", L"tray"});
    if (!request.action.empty()) {
        auto action = utf8ToWide(request.action);
        if (!action) {
            if (error) *error = "error.action.unknown";
            return {};
        }
        args.insert(args.end(), {L"--action", std::move(*action)});
    }
    if (!request.files.empty()) args.insert(args.end(), {L"--files-from", request.files.native()});
    return launchProcess(executableDir() / L"mt-palette.exe", args, error);
}

WinHandle launchStudio(std::string* error) {
    return launchProcess(executableDir() / L"mt-studio.exe", {}, error);
}

WinHandle launchWorker(const Json& job, std::string* error) {
    const auto file = stage(job, error);
    if (file.empty()) return {};
    auto process = launchProcess(executableDir() / L"mt-worker.exe", {L"--job", file.native()}, error);
    if (!process) removeStagedFile(file);
    return process;
}

std::filesystem::path stageFiles(const Json& files, std::string* error) { return stage(files, error); }

void removeStagedFile(const std::filesystem::path& file) {
    if (!file.empty()) DeleteFileW(file.c_str());
}

}
