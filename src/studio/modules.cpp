#include "modules.h"

#include "engines/engines.h"
#include "setup/fetch.h"
#include "setup/engine_access.h"

#include <set>
#include "setup/home.h"
#include "shared/paths.h"
#include "shared/process_launch.h"
#include "shared/strings.h"
#include "shared/win_handle.h"

#include <memory>
#include <thread>

namespace mt::studio {
namespace {

constexpr wchar_t onlyOne[] = L"Local\\MultiTool.Studio.Modules";

Json failedReport(std::string_view key, std::string_view detail = {}) {
    return Json::Object{{"report", Json::Object{{"ok", false}, {"error", key}, {"detail", detail}}}};
}

ModuleSelection chosen(const Json& selected) {
    ModuleSelection result;
    for (const auto& id : selected.asArray()) result.insert(id.asString());
    return result;
}

struct Running {
    WinHandle process, output;
};

std::optional<Running> launch(std::wstring command, bool piped) {
    SECURITY_ATTRIBUTES inherited{sizeof(inherited), nullptr, TRUE};
    HANDLE read = nullptr, write = nullptr;
    if (piped && !CreatePipe(&read, &write, &inherited, 0)) return std::nullopt;
    WinHandle output(read), input(write);
    if (piped) SetHandleInformation(read, HANDLE_FLAG_INHERIT, 0);
    SIZE_T size = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
    std::vector<std::byte> memory(size);
    STARTUPINFOEXW startup{};
    startup.StartupInfo.cb = sizeof(startup);
    startup.lpAttributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(memory.data());
    if (!InitializeProcThreadAttributeList(startup.lpAttributeList, 1, 0, &size)) return std::nullopt;
    const std::unique_ptr<_PROC_THREAD_ATTRIBUTE_LIST, decltype(&DeleteProcThreadAttributeList)> attributes(startup.lpAttributeList, DeleteProcThreadAttributeList);
    if (piped) {
        startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
        startup.StartupInfo.hStdOutput = write;
        if (!UpdateProcThreadAttribute(startup.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, &write, sizeof(write), nullptr, nullptr)) return std::nullopt;
    }
    PROCESS_INFORMATION started{};
    if (!CreateProcessW(Modules::program().c_str(), command.data(), nullptr, nullptr, piped, EXTENDED_STARTUPINFO_PRESENT, nullptr, nullptr, &startup.StartupInfo, &started)) return std::nullopt;
    CloseHandle(started.hThread);
    AllowSetForegroundWindow(started.dwProcessId);
    return Running{WinHandle(started.hProcess), std::move(output)};
}

Json follow(const Running& running, const std::function<void(Json)>& post) {
    std::string text;
    Json last = failedReport("setup.error.unexpected");
    char buffer[4096];
    for (DWORD count = 0; ReadFile(running.output.get(), buffer, sizeof(buffer), &count, nullptr) && count;) {
        text.append(buffer, count);
        for (std::size_t end; (end = text.find('\n')) != text.npos; text.erase(0, end + 1)) {
            auto line = parseJson(std::string_view(text).substr(0, end));
            if (!line) continue;
            if (line->find("report")) last = std::move(*line);
            else post(std::move(*line));
        }
    }
    return last;
}

}

std::filesystem::path Modules::program() { return executableDir() / L"setup" / L"mt-setup.exe"; }

const setup::Session& Modules::session() {
    if (!session_) session_ = setup::openSession(program(), executableDir(), false);
    return *session_;
}

Json Modules::list() {
    std::error_code error;
    const bool ready = std::filesystem::exists(program(), error);
    const auto catalog = loadModules(assetsDir());
    Json::Array engines;
    std::set<std::string_view> seen;
    if (catalog) for (const auto& group : catalog->groups) for (const auto& item : group.items)
        for (const auto& id : item.optional) if (seen.insert(id).second)
            if (const auto* info = findEngineInfo(id)) engines.push_back(setup::optionalEngineState(*info));
    if (!ready) return Json::Object{{"available", false}, {"groups", Json::Array{}}, {"selected", Json::Array{}},
        {"optional", std::move(engines)}};
    session_.reset();
    const auto& now = session();
    const auto files = now.files();
    Json::Array groups, selected;
    for (const auto& group : now.catalog.groups) {
        Json::Array items;
        for (const auto& item : group.items) items.push_back(Json::Object{{"id", item.id}, {"size", setup::moduleSize(now.catalog, item, files)}});
        groups.push_back(Json::Object{{"id", group.id}, {"items", std::move(items)}});
    }
    for (const auto& id : now.selected) selected.emplace_back(id);
    return Json::Object{{"available", now.main.has_value()}, {"groups", std::move(groups)}, {"selected", std::move(selected)}, {"optional", std::move(engines)}};
}

Json Modules::measure(const Json& selected) {
    const auto& now = session();
    const auto modules = chosen(selected);
    std::uint64_t bytes = 0;
    Json::Array names;
    for (const auto& id : setup::absentEngines(now.catalog, modules, now.packages(), now.folder)) {
        const auto size = setup::engineDownloadSize(id, false);
        if (!size) continue;
        bytes += size;
        names.emplace_back(engineName(id));
    }
    return Json::Object{{"disk", setup::selectionSize(now.catalog, modules, now.files())}, {"download", bytes}, {"engines", std::move(names)}};
}

void Modules::apply(const Json& selected, bool download, std::function<void(Json)> post) {
    std::thread([selected, download, post = std::move(post)] {
        const WinHandle turn(CreateMutexW(nullptr, FALSE, onlyOne));
        if (!turn || WaitForSingleObject(turn.get(), 0) == WAIT_TIMEOUT) return post(failedReport("setup.error.twice"));
        const auto file = std::filesystem::temp_directory_path() / (L"multitool-modules-" + std::to_wstring(GetCurrentProcessId()) + L".json");
        std::string error;
        Json result = failedReport("setup.error.write");
        if (writeFileAtomic(file, dumpJson(selected), &error)) {
            const auto running = launch(quoteArgument(program().native()) + L" --quiet --no-start --selection " + quoteArgument(file.native()) + (download ? L" --download" : L""), true);
            result = running ? follow(*running, post) : failedReport("setup.error.no_package");
        }
        DeleteFileW(file.c_str());
        ReleaseMutex(turn.get());
        post(std::move(result));
    }).detach();
}

void Modules::changeEngine(std::string id, bool remove, std::function<void(Json)> post) {
    std::thread([id = std::move(id), remove, post = std::move(post)] {
        try {
            post(Json::Object{{"report", setup::changeOptionalEngine(id, remove, {}, post)}});
        } catch (...) {
            post(failedReport("setup.error.unexpected"));
        }
    }).detach();
}

std::filesystem::path Modules::homeInside(const std::filesystem::path& chosen) {
    std::error_code error;
    return std::filesystem::is_empty(chosen, error) ? chosen : chosen / L"MultiTool";
}

std::string Modules::homeProblem(const std::filesystem::path& home) {
    std::error_code error;
    if (isPortable()) return "setup.error.portable";
    if (!std::filesystem::exists(program(), error)) return "setup.error.no_package";
    if (const auto problem = setup::homeProblem(home, executableDir()); !problem.empty()) return problem;
    return !std::filesystem::exists(home, error) || std::filesystem::is_empty(home, error) ? std::string() : "setup.error.home_busy";
}

bool Modules::move(const std::filesystem::path& home) {
    return launch(quoteArgument(program().native()) + L" --move-home " + quoteArgument(home.native()), false).has_value();
}

}
