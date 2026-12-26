#include "cleaning.h"

#include <algorithm>
#include <map>
#include <set>
#include <unordered_map>

namespace mt::files {
namespace {

constexpr std::uint64_t part = 65536;

struct Copy {
    std::wstring path;
    std::int64_t modified = 0, created = 0;
};

std::string digest(const std::wstring& path, std::uint64_t size, bool whole, std::vector<std::uint8_t>& buffer, Meter& meter, const web::Call& call) {
    const WinHandle file(CreateFileW(extended(path).c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
        FILE_FLAG_OPEN_NO_RECALL | FILE_FLAG_SEQUENTIAL_SCAN, nullptr));
    if (!file) fail(GetLastError(), path);
    if (sizeOf(file.get(), path) != size) throw web::ToolError("changed");
    Hasher hasher("sha256");
    meter.at(path);
    if (whole) {
        std::uint64_t done = 0;
        for (;;) {
            web::stopIfAsked(call);
            const auto count = readSome(file.get(), buffer, path);
            if (!count) break;
            hasher.add({buffer.data(), count});
            meter.add(count);
            done += count;
        }
        if (done != size) throw web::ToolError("changed");
    } else {
        for (const auto at : {std::uint64_t(0), size - part}) {
            LARGE_INTEGER position{};
            position.QuadPart = static_cast<LONGLONG>(at);
            if (!SetFilePointerEx(file.get(), position, nullptr, FILE_BEGIN)) fail(GetLastError(), path);
            hasher.add({buffer.data(), readSome(file.get(), std::span(buffer).first(part), path)});
        }
        meter.add(2 * part);
    }
    return hasher.finish();
}

std::vector<std::vector<Copy>> split(std::vector<Copy> group, std::uint64_t size, bool whole, std::vector<std::uint8_t>& buffer, Meter& meter, Skipped& skipped, const web::Call& call) {
    std::map<std::string, std::vector<Copy>> found;
    for (auto& copy : group) {
        web::stopIfAsked(call);
        try {
            found[digest(copy.path, size, whole, buffer, meter, call)].push_back(copy);
        } catch (const web::ToolError& error) {
            if (error.key == "tools.error.cancelled") throw;
            skipped.add(copy.path, error.key == "changed" ? "changed" : error.key == "files.error.in_use" ? "in_use" : error.key == "files.error.denied" ? "denied" : "unreadable");
        }
    }
    std::vector<std::vector<Copy>> result;
    for (auto& [key, list] : found) if (list.size() > 1) result.push_back(std::move(list));
    return result;
}

Json find(const Json& input, web::Call& call) {
    const bool empty = input["empty"].asBool();
    const auto smallest = static_cast<std::uint64_t>(std::max<std::int64_t>(input["smallest"].asInt(1), empty ? 0 : 1));
    Skipped skipped;
    std::unordered_map<std::uint64_t, std::vector<Copy>> sizes;
    std::uint64_t files = 0, links = 0;
    Meter looking(call, 0);
    Walk options{.care = Care::Change};
    options.visit = [&](const std::wstring& folder, const std::vector<Entry>& entries) {
        looking.at(folder);
        for (const auto& entry : entries) {
            if (entry.folder()) continue;
            ++files;
            looking.add(1);
            if (entry.link() || (entry.attributes & FILE_ATTRIBUTE_SYSTEM)) continue;
            const bool wanted = entry.size ? entry.size >= smallest : empty;
            if (!wanted) continue;
            if (entry.cloud()) {
                skipped.add(joined(folder, entry.name), "cloud");
                continue;
            }
            sizes[entry.size].push_back({joined(folder, entry.name), entry.modified, entry.created});
        }
    };
    walk(walkRoots(pathsFrom(input["folders"]), Care::Change, skipped), options, skipped, call);

    struct Group { std::uint64_t size; std::vector<Copy> copies; };
    std::vector<Group> groups;
    for (auto& [size, copies] : sizes) {
        if (copies.size() < 2) continue;
        web::stopIfAsked(call);
        std::set<std::string> seen;
        std::vector<Copy> separate;
        for (auto& copy : copies) {
            const WinHandle file(CreateFileW(extended(copy.path).c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_OPEN_NO_RECALL, nullptr));
            const auto id = file ? identity(file.get()) : std::nullopt;
            FILE_BASIC_INFO basic{};
            if (!id || !GetFileInformationByHandleEx(file.get(), FileBasicInfo, &basic, sizeof(basic))) {
                skipped.add(copy.path, "unreadable");
                continue;
            }
            if (!seen.insert(*id).second) {
                ++links;
                continue;
            }
            copy.modified = basic.LastWriteTime.QuadPart, copy.created = basic.CreationTime.QuadPart;
            separate.push_back(std::move(copy));
        }
        if (separate.size() > 1) groups.push_back({size, std::move(separate)});
    }
    sizes.clear();
    std::ranges::sort(groups, std::greater{}, &Group::size);

    std::vector<std::uint8_t> buffer(1 << 20);
    std::uint64_t early = 0;
    for (const auto& group : groups) if (group.size > 2 * part) early += group.copies.size() * 2 * part;
    Meter first(call, early);
    std::vector<Group> close;
    for (auto& group : groups) {
        if (group.size <= 2 * part) close.push_back(std::move(group));
        else for (auto& same : split(std::move(group.copies), group.size, false, buffer, first, skipped, call)) close.push_back({group.size, std::move(same)});
    }
    std::uint64_t total = 0;
    for (const auto& group : close) total += group.size * group.copies.size();
    Meter second(call, total);
    Json::Array found;
    for (auto& group : close) {
        std::vector<std::vector<Copy>> equal;
        if (group.size) equal = split(std::move(group.copies), group.size, true, buffer, second, skipped, call);
        else equal.push_back(std::move(group.copies));
        for (const auto& same : equal) {
            Json::Array list;
            for (const auto& copy : same) list.push_back(Json::Object{{"path", narrow(copy.path)}, {"modified", milliseconds(copy.modified)}, {"created", milliseconds(copy.created)}});
            found.push_back(Json::Object{{"size", group.size}, {"files", std::move(list)}});
        }
    }
    return Json::Object{{"groups", std::move(found)}, {"files", files}, {"links", links}, {"skipped", skipped.json()}};
}

Json recycleCopies(const Json& input, web::Call& call) {
    struct Group { std::vector<Known> keep, remove; };
    std::vector<Group> groups;
    std::set<std::wstring> kept, seen;
    std::set<std::string> identities;
    std::uint64_t total = 0, bytes = 0;
    for (const auto& item : input["groups"].asArray()) {
        Group group{knownFrom(item["keep"]), knownFrom(item["remove"])};
        for (const auto& file : group.keep) {
            kept.insert(folded(file.path));
            if (auto id = identity(file.path)) identities.insert(std::move(*id));
        }
        for (const auto& file : group.remove) total += file.size;
        groups.push_back(std::move(group));
    }
    Json::Array failed, removed;
    Meter meter(call, total);
    for (const auto& [keep, remove] : groups) {
        const Known* original = nullptr;
        WinHandle guard;
        for (const auto& file : keep) {
            const auto entry = describe(file.path);
            if (!entry || entry->cloud() || changedSince(file)) continue;
            guard.reset(CreateFileW(extended(file.path).c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr));
            if (!guard) continue;
            original = &file;
            break;
        }
        std::vector<Known> good;
        for (const auto& file : remove) {
            const auto refuse = [&](const web::ToolError& error) { failed.push_back(failureOf(file.path, error)); };
            try {
                web::stopIfAsked(call);
                const auto entry = describe(file.path);
                const auto id = identity(file.path);
                if (!seen.insert(folded(file.path)).second) continue;
                if (kept.contains(folded(file.path)) || !id || identities.contains(*id)) refuse(web::ToolError("file.duplicates.error.same"));
                else if (!original || file.size != original->size) refuse(web::ToolError("file.duplicates.error.no_copy"));
                else if (!entry || entry->cloud() || difference(original->path, file.path, meter, call) >= 0) refuse(web::ToolError("files.error.changed"));
                else good.push_back(file);
            } catch (const web::ToolError& error) {
                refuse(error);
            }
        }
        if (good.empty() || call.stop.stop_requested()) continue;
        auto result = recycleKnown(good, call);
        for (auto& item : result["failed"].asArray()) failed.push_back(std::move(item));
        for (auto& item : result["removed"].asArray()) removed.push_back(std::move(item));
        bytes += static_cast<std::uint64_t>(result["bytes"].asInt());
    }
    return Json::Object{{"removed", std::move(removed)}, {"bytes", bytes}, {"failed", std::move(failed)}};
}

}

void addDuplicates(web::Module& module) {
    module.operations["file.duplicates.find"] = find;
    module.operations["file.duplicates.recycle"] = recycleCopies;
}

}
