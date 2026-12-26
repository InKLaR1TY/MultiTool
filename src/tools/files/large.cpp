#include "cleaning.h"

#include <algorithm>

namespace mt::files {
namespace {

Json find(const Json& input, web::Call& call) {
    const auto count = static_cast<std::size_t>(std::clamp<std::int64_t>(input["count"].asInt(200), 1, 5000));
    const auto smallest = static_cast<std::uint64_t>(std::max<std::int64_t>(input["smallest"].asInt(), 1));
    const auto older = input["older"].asInt();
    Skipped skipped;
    struct Found { std::wstring path; std::uint64_t size; std::int64_t modified; bool cloud; };
    std::vector<Found> best;
    const auto larger = [](const Found& a, const Found& b) { return a.size > b.size; };
    std::uint64_t files = 0, bytes = 0;
    Meter meter(call, 0);
    Walk options{.care = Care::Change};
    options.visit = [&](const std::wstring& folder, const std::vector<Entry>& entries) {
        meter.at(folder);
        for (const auto& entry : entries) {
            if (entry.folder() || entry.link()) continue;
            ++files;
            bytes += entry.size;
            meter.add(1);
            if (entry.size < smallest || (entry.attributes & FILE_ATTRIBUTE_SYSTEM) || (older && milliseconds(entry.modified) > older)) continue;
            if (best.size() == count && entry.size <= best.front().size) continue;
            best.push_back({joined(folder, entry.name), entry.size, entry.modified, entry.cloud()});
            std::ranges::push_heap(best, larger);
            if (best.size() > count) {
                std::ranges::pop_heap(best, larger);
                best.pop_back();
            }
        }
    };
    walk(walkRoots(pathsFrom(input["folders"]), Care::Change, skipped), options, skipped, call);
    for (auto& file : best) if (const auto entry = describe(file.path)) file.size = entry->size, file.modified = entry->modified;
    std::ranges::sort(best, larger);
    Json::Array items;
    for (const auto& file : best) items.push_back(Json::Object{{"path", narrow(file.path)}, {"size", file.size}, {"modified", milliseconds(file.modified)}, {"cloud", file.cloud}});
    return Json::Object{{"items", std::move(items)}, {"files", files}, {"bytes", bytes}, {"skipped", skipped.json()}};
}

}

void addLarge(web::Module& module) {
    module.operations["file.large.find"] = find;
    module.operations["file.large.recycle"] = [](const Json& input, web::Call& call) { return recycleKnown(knownFrom(input["items"]), call); };
}

}
