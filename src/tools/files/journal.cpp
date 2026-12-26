#include "common.h"

#include "shared/paths.h"
#include "shared/strings.h"

#include <algorithm>
#include <cstdio>

namespace mt::files {
namespace {

constexpr std::size_t kept = 200;
constexpr std::size_t largest = 512 * 1024 * 1024;

std::filesystem::path undoFolder() { return dataDir() / L"undo"; }

std::vector<std::wstring> journals(std::wstring_view tool = {}) {
    std::vector<std::wstring> names;
    std::error_code error;
    for (std::filesystem::directory_iterator it(undoFolder(), error), end; !error && it != end; it.increment(error)) {
        const auto name = it->path().stem().native();
        const auto dash = name.find(L'-');
        if (it->path().extension() != L".jsonl" || dash == name.npos) continue;
        if (tool.empty() || (name.size() > dash + tool.size() + 1 && name.substr(dash + 1).starts_with(std::wstring(tool) + L"-"))) names.push_back(name);
    }
    std::ranges::sort(names, std::greater{});
    return names;
}

struct Log {
    Json header;
    std::vector<Json> steps;
    std::int64_t items = -1;
};

std::optional<Log> parse(std::string_view text) {
    Log log;
    while (!text.empty()) {
        const auto end = text.find('\n');
        if (end == text.npos) break;
        auto line = parseJson(text.substr(0, end));
        text.remove_prefix(end + 1);
        if (!line || !line->isObject()) continue;
        if (line->find("tool")) log.header = std::move(*line);
        else if (line->find("drop")) { if (!log.steps.empty()) log.steps.pop_back(); }
        else if (const auto* items = line->find("items")) log.items = items->asInt();
        else if (const auto* moved = line->find("moved")) {
            if (log.steps.empty()) continue;
            for (const auto name : {"size", "modified"}) log.steps.back()[name] = (*line)[name];
            log.steps.back()["id"] = *moved;
        }
        else log.steps.push_back(std::move(*line));
    }
    if (log.header.isNull()) return std::nullopt;
    return log;
}

DWORD folderFor(const std::wstring& path) {
    const auto folder = folderOf(path);
    if (folder.size() <= 3 || exists(folder)) return ERROR_SUCCESS;
    if (const auto code = folderFor(folder)) return code;
    return CreateDirectoryW(extended(folder).c_str(), nullptr) ? ERROR_SUCCESS : GetLastError();
}

bool gone(const std::wstring& path) { return presence(path) == ERROR_FILE_NOT_FOUND && presence(folderOf(path)) == ERROR_SUCCESS; }

DWORD moveAnywhere(const std::wstring& from, const std::wstring& to, const web::Call* acrossDisks) {
    if (!acrossDisks || !pretended().other) {
        if (MoveFileExW(extended(from).c_str(), extended(to).c_str(), acrossDisks ? MOVEFILE_WRITE_THROUGH : 0)) return ERROR_SUCCESS;
        if (const auto code = GetLastError(); !acrossDisks || code != ERROR_NOT_SAME_DEVICE) return code;
    }
    transfer(from, to, *acrossDisks, true);
    return ERROR_SUCCESS;
}

DWORD setTimes(const std::wstring& path, const Json& step) {
    const WinHandle file(CreateFileW(extended(path).c_str(), FILE_READ_ATTRIBUTES | FILE_WRITE_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
        FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
    if (!file) return GetLastError();
    FILE_BASIC_INFO now{};
    if (!GetFileInformationByHandleEx(file.get(), FileBasicInfo, &now, sizeof(now))) return GetLastError();
    const auto& set = step["set"];
    if (const auto* created = set.find("created"); created && created->asInt() != now.CreationTime.QuadPart) return ERROR_REVISION_MISMATCH;
    if (const auto* modified = set.find("modified"); modified && modified->asInt() != now.LastWriteTime.QuadPart) return ERROR_REVISION_MISMATCH;
    FILETIME times[3]{};
    const FILETIME* given[3]{};
    const char* names[] = {"created", "accessed", "modified"};
    for (int i = 0; i < 3; ++i) if (const auto* value = step.find(names[i])) times[i] = filetime(value->asInt()), given[i] = &times[i];
    return SetFileTime(file.get(), given[0], given[1], given[2]) ? ERROR_SUCCESS : GetLastError();
}

bool steadyIds(const std::wstring& path) {
    const WinHandle file(CreateFileW(extended(path).c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
    DWORD flags = 0;
    return file && GetVolumeInformationByHandleW(file.get(), nullptr, 0, nullptr, nullptr, &flags, nullptr, 0) && (flags & FILE_SUPPORTS_OPEN_BY_FILE_ID);
}

bool sameAsMoved(const std::wstring& path, const Json& step) {
    const auto* id = step.find("id");
    if (!id || identity(path) == id->asString()) return true;
    const auto entry = describe(path);
    return entry && !steadyIds(path) && (entry->folder() || (static_cast<std::int64_t>(entry->size) == step["size"].asInt() && entry->modified == step["modified"].asInt()));
}

void rememberMoved(const std::wstring& to, Journal& journal) {
    const auto id = identity(to);
    const auto entry = describe(to);
    if (id && entry) journal.moved(Json::Object{{"moved", *id}, {"size", entry->size}, {"modified", entry->modified}});
}

std::optional<Json> reverse(const Json& step, const web::Call& call) {
    if (const auto* made = step.find("made")) {
        RemoveDirectoryW(extended(pathFrom(*made)).c_str());
        return std::nullopt;
    }
    if (const auto* times = step.find("times")) {
        const auto path = pathFrom(*times);
        const auto code = setTimes(path, step);
        if (code == ERROR_REVISION_MISMATCH) return failureOf(path, web::ToolError("files.error.changed_since"));
        return code ? std::optional(failureOf(path, code)) : std::nullopt;
    }
    if (const auto* copied = step.find("copied")) {
        const auto path = pathFrom(*copied);
        if (gone(path)) return std::nullopt;
        const auto entry = describe(path);
        if (!entry) return failureOf(path, ERROR_PATH_NOT_FOUND);
        if (static_cast<std::int64_t>(entry->size) != step["size"].asInt() || entry->modified != step["modified"].asInt()) return failureOf(path, web::ToolError("files.error.changed_since"));
        auto failed = recycle({path}, call);
        return failed.empty() ? std::nullopt : std::optional(std::move(failed.front()));
    }
    const auto from = pathFrom(step["from"]), to = pathFrom(step["to"]);
    if (const auto code = presence(to)) return failureOf(to, code);
    if (!sameAsMoved(to, step)) return failureOf(to, web::ToolError("files.error.changed_since"));
    if (exists(from)) {
        const auto entry = describe(from);
        if (!equalsIgnoreCase(from, to) || (entry && entry->name == nameOf(from))) return failureOf(to, ERROR_ALREADY_EXISTS);
    }
    if (const auto code = folderFor(from)) return failureOf(to, code);
    try {
        const auto code = moveAnywhere(to, from, &call);
        return code ? std::optional(failureOf(to, code)) : std::nullopt;
    } catch (const web::ToolError& error) {
        return failureOf(to, error);
    }
}

std::filesystem::path fileOf(std::string_view tool, const std::string& id) {
    const auto name = wide(id);
    const auto known = journals(wide(std::string(tool)));
    if (std::ranges::find(known, name) == known.end()) throw web::ToolError("files.error.no_undo");
    return undoFolder() / (name + L".jsonl");
}

}

Journal::Journal(std::string_view tool) {
    std::error_code error;
    std::filesystem::create_directories(undoFolder(), error);
    auto all = journals();
    for (std::size_t i = kept; i < all.size(); ++i) DeleteFileW((undoFolder() / (all[i] + L".jsonl")).c_str());
    const auto time = milliseconds(nowTicks());
    char stamp[32];
    std::snprintf(stamp, sizeof(stamp), "%015lld", static_cast<long long>(time));
    id_ = std::string(stamp) + "-" + std::string(tool) + "-" + randomName();
    file_ = undoFolder() / (wide(id_) + L".jsonl");
    handle_.reset(CreateFileW(file_.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr));
    line(Json::Object{{"tool", tool}, {"time", time}, {"version", 1}});
}

void Journal::line(const Json& value) {
    const auto text = dumpJson(value) + "\n";
    DWORD written = 0;
    if (!handle_ || !WriteFile(handle_.get(), text.data(), static_cast<DWORD>(text.size()), &written, nullptr) || written != text.size()) throw web::ToolError("files.error.journal");
}

void Journal::step(const Json& step) {
    line(step);
    ++steps_;
}

void Journal::moved(const Json& facts) {
    const auto text = dumpJson(facts) + "\n";
    DWORD written = 0;
    if (handle_) WriteFile(handle_.get(), text.data(), static_cast<DWORD>(text.size()), &written, nullptr);
}

void Journal::dropLast() {
    line(Json::Object{{"drop", 1}});
    --steps_;
}

std::string Journal::finish(std::size_t items) {
    if (steps_ && items) line(Json::Object{{"items", items}});
    handle_.reset();
    if (steps_) return id_;
    DeleteFileW(file_.c_str());
    return {};
}

FILETIME filetime(std::int64_t ticks) { return {static_cast<DWORD>(ticks), static_cast<DWORD>(ticks >> 32)}; }

DWORD moveItem(const std::wstring& from, const std::wstring& to, Journal& journal, const web::Call* acrossDisks) {
    journal.step(Json::Object{{"from", narrow(from)}, {"to", narrow(to)}});
    try {
        const auto code = moveAnywhere(from, to, acrossDisks);
        if (code) journal.dropLast();
        else rememberMoved(to, journal);
        return code;
    } catch (const web::ToolError&) {
        journal.dropLast();
        throw;
    }
}

void makeFolders(const std::wstring& folder, Journal& journal) {
    if (folder.size() <= 3 || exists(folder)) return;
    makeFolders(folderOf(folder), journal);
    journal.step(Json::Object{{"made", narrow(folder)}});
    if (CreateDirectoryW(extended(folder).c_str(), nullptr)) return;
    const auto code = GetLastError();
    journal.dropLast();
    if (code != ERROR_ALREADY_EXISTS) fail(code, folder);
}

Json lastJournal(std::string_view tool) {
    for (const auto& name : journals(wide(std::string(tool)))) {
        const auto text = readFile(undoFolder() / (name + L".jsonl"));
        const auto log = text ? parse(*text) : std::nullopt;
        if (!log || log->steps.empty()) continue;
        std::string folder;
        std::int64_t count = 0;
        for (const auto& step : log->steps) {
            const auto* path = step.find("from") ? step.find("from") : step.find("times") ? step.find("times") : step.find("copied");
            if (!path) continue;
            ++count;
            if (folder.empty()) folder = narrow(folderOf(pathFrom(*path)));
        }
        return Json::Object{{"id", narrow(name)}, {"time", log->header["time"].asInt()}, {"count", log->items >= 0 ? log->items : count}, {"folder", folder}};
    }
    return Json::Object{};
}

Json undoJournal(std::string_view tool, const std::string& id, const web::Call& call) {
    const auto file = fileOf(tool, id);
    const WinHandle lock(CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr));
    const WinHandle alone(CreateFileW(file.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr));
    if (!lock || !alone) fail(GetLastError());
    std::string text(static_cast<std::size_t>(std::min<std::uint64_t>(sizeOf(lock.get(), file), largest)), '\0');
    text.resize(readSome(lock.get(), {reinterpret_cast<std::uint8_t*>(text.data()), text.size()}, file));
    const auto log = parse(text);
    if (!log) throw web::ToolError("files.error.no_undo");
    Json::Array failed;
    std::vector<Json> remaining;
    std::size_t done = 0;
    bool cancelled = false;
    Meter meter(call, log->steps.size());
    for (auto step = log->steps.rbegin(); step != log->steps.rend(); ++step) {
        cancelled = cancelled || call.stop.stop_requested();
        if (cancelled) {
            remaining.push_back(*step);
            continue;
        }
        if (auto problem = reverse(*step, call)) {
            const auto* to = step->find("to") ? step->find("to") : step->find("times");
            if (!to || !gone(pathFrom(*to))) remaining.push_back(*step);
            if ((*problem)["key"].asString() == "tools.error.cancelled") cancelled = true;
            else failed.push_back(std::move(*problem));
        } else if (!step->find("made")) ++done;
        meter.add(1);
    }
    const bool untouched = !done && (cancelled || !failed.empty());
    if (!untouched && remaining.empty()) DeleteFileW(file.c_str());
    else if (!untouched) {
        auto rest = dumpJson(log->header) + "\n";
        for (auto step = remaining.rbegin(); step != remaining.rend(); ++step) rest += dumpJson(*step) + "\n";
        SetFilePointer(alone.get(), 0, nullptr, FILE_BEGIN);
        DWORD written = 0;
        if (!WriteFile(alone.get(), rest.data(), static_cast<DWORD>(rest.size()), &written, nullptr) || !SetEndOfFile(alone.get())) throw web::ToolError("files.error.journal");
    }
    return Json::Object{{"done", done}, {"failed", std::move(failed)}, {"cancelled", cancelled}};
}

void addUndo(web::Module& module, const std::string& tool) {
    module.operations[tool + ".undo_info"] = [tool](const Json&, web::Call&) { return lastJournal(tool); };
    module.operations[tool + ".undo"] = [tool](const Json& input, web::Call& call) { return undoJournal(tool, input["id"].asString(), call); };
    module.operations[tool + ".forget"] = [tool](const Json& input, web::Call&) {
        DeleteFileW(fileOf(tool, input["id"].asString()).c_str());
        return Json();
    };
}

}
