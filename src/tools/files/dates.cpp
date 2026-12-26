#include "common.h"

namespace mt::files {
namespace {

constexpr std::int64_t earliest = -11644473600000 + 1, latest = 253402300799999;

DWORD change(const std::wstring& path, const Json& item, Journal& journal) {
    const WinHandle file(CreateFileW(extended(path).c_str(), FILE_READ_ATTRIBUTES | FILE_WRITE_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
        FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
    if (!file) return GetLastError();
    FILE_BASIC_INFO before{};
    if (!GetFileInformationByHandleEx(file.get(), FileBasicInfo, &before, sizeof(before))) return GetLastError();
    FILETIME times[3]{};
    const FILETIME* given[3]{};
    const char* names[] = {"created", "accessed", "modified"};
    for (int i = 0; i < 3; ++i) {
        const auto* value = item.find(names[i]);
        if (!value) continue;
        const auto time = value->isInt() ? value->asInt() : static_cast<std::int64_t>(value->asDouble());
        if (time < earliest || time > latest) return ERROR_INVALID_TIME;
        times[i] = filetime(ticksFrom(time));
        given[i] = &times[i];
    }
    const auto step = [&](std::int64_t created, std::int64_t modified) {
        Json::Object set, line{{"times", narrow(path)}};
        if (given[0]) line.emplace_back("created", before.CreationTime.QuadPart), set.emplace_back("created", created);
        if (given[1]) line.emplace_back("accessed", before.LastAccessTime.QuadPart);
        if (given[2]) line.emplace_back("modified", before.LastWriteTime.QuadPart), set.emplace_back("modified", modified);
        line.emplace_back("set", std::move(set));
        journal.step(std::move(line));
    };
    const auto whole = [](const FILETIME& time) { return (static_cast<std::int64_t>(time.dwHighDateTime) << 32) | time.dwLowDateTime; };
    step(whole(times[0]), whole(times[2]));
    if (!SetFileTime(file.get(), given[0], given[1], given[2])) {
        const auto code = GetLastError();
        journal.dropLast();
        return code;
    }
    FILE_BASIC_INFO after{};
    if (GetFileInformationByHandleEx(file.get(), FileBasicInfo, &after, sizeof(after)) &&
        ((given[0] && after.CreationTime.QuadPart != whole(times[0])) || (given[2] && after.LastWriteTime.QuadPart != whole(times[2])))) {
        journal.dropLast();
        step(after.CreationTime.QuadPart, after.LastWriteTime.QuadPart);
    }
    return ERROR_SUCCESS;
}

Json apply(const Json& input, web::Call& call) {
    const auto& items = input["items"].asArray();
    if (items.size() > maxItems) throw web::ToolError("files.error.many");
    Journal journal("file.dates");
    Json::Array failed;
    std::size_t done = 0;
    Meter meter(call, items.size());
    bool cancelled = false;
    for (const auto& item : items) {
        if (call.stop.stop_requested()) {
            cancelled = true;
            break;
        }
        const auto path = pathFrom(item["path"]);
        if (systemPlace(path, Care::Change)) failed.push_back(failureOf(path, web::ToolError("files.error.system")));
        else if (const auto code = change(path, item, journal)) failed.push_back(failureOf(path, code));
        else ++done;
        meter.at(path);
        meter.add(1);
    }
    return Json::Object{{"done", done}, {"failed", std::move(failed)}, {"cancelled", cancelled}, {"undo", journal.finish(done)}};
}

}

void addDates(web::Module& module) {
    module.operations["file.dates.list"] = listItems;
    module.operations["file.dates.apply"] = apply;
    addUndo(module, "file.dates");
}

}
