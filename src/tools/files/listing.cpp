#include "common.h"

#include <shlwapi.h>

#include <algorithm>

namespace mt::files {
namespace {

struct Reader {
    int depth;
    bool files, hidden;
    Skipped& skipped;
    const web::Call& call;
    Meter& meter;
    Json::Array items;

    std::pair<std::uint64_t, std::uint64_t> read(const std::wstring& folder, const std::wstring& name, int level) {
        web::stopIfAsked(call);
        std::vector<Entry> entries;
        if (const auto code = listFolder(folder, entries)) {
            skipped.add(folder, code == ERROR_ACCESS_DENIED ? "denied" : "unreadable");
            return {};
        }
        meter.at(folder);
        meter.add(entries.size());
        std::ranges::sort(entries, [](const Entry& a, const Entry& b) { return a.folder() != b.folder() ? a.folder() : StrCmpLogicalW(a.name.c_str(), b.name.c_str()) < 0; });
        std::uint64_t size = 0, count = 0;
        for (const auto& entry : entries) {
            if (!hidden && entry.hidden()) continue;
            const auto path = joined(folder, entry.name), shown = name.empty() ? entry.name : joined(name, entry.name);
            if (!entry.folder()) size += entry.size, ++count;
            const bool visible = level < depth && (entry.folder() || files);
            const auto index = items.size();
            if (visible) {
                if (index >= maxItems) throw web::ToolError("files.error.many");
                items.push_back(Json::Object{{"name", narrow(shown)}, {"level", level}, {"directory", entry.folder()}, {"size", entry.size}, {"modified", milliseconds(entry.modified)}, {"created", milliseconds(entry.created)}, {"files", 0}});
            }
            if (!entry.folder()) continue;
            if (entry.link()) skipped.add(path, "link");
            else if (systemPlace(path, Care::Read)) skipped.add(path, "system");
            else {
                const auto [bytes, inner] = read(path, shown, level + 1);
                size += bytes, count += inner;
                if (visible) items[index]["size"] = bytes, items[index]["files"] = inner;
            }
        }
        return {size, count};
    }
};

Json scan(const Json& input, web::Call& call) {
    Skipped skipped;
    const auto folder = pathFrom(input["folder"]);
    const auto entry = describe(folder);
    if (!entry) fail(ERROR_FILE_NOT_FOUND, folder);
    if (!entry->folder()) throw web::ToolError("files.error.not_folder");
    Meter meter(call, 0);
    Reader reader{static_cast<int>(std::clamp<std::int64_t>(input["depth"].asInt(1), 1, 200)), input["files"].asBool(true), input["hidden"].asBool(), skipped, call, meter, {}};
    const auto [size, files] = reader.read(folder, {}, 0);
    return Json::Object{{"folder", narrow(folder)}, {"items", std::move(reader.items)}, {"size", size}, {"files", files}, {"skipped", skipped.json()}};
}

}

void addListing(web::Module& module) {
    module.operations["file.listing.scan"] = scan;
    addSave(module, "file.listing");
}

}
