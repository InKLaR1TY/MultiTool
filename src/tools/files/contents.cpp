#include "contents.h"

#include "refusals.h"

#include <algorithm>

namespace mt::files {
namespace {

Target targetOf(const std::wstring& path, const Entry& entry) {
    return {path, identity(path).value_or(std::string()), entry.folder() ? 0 : entry.size, entry.folder() ? 0 : entry.modified, entry.folder()};
}

std::optional<std::string> problemOf(const std::wstring& path, const std::optional<Entry>& entry) {
    if (!entry) return "tools.error.path";
    if (entry->link()) return "files.error.link";
    if (auto place = neverDelete(path)) return place;
    if (!recycleBinFor()(path)) return "files.error.no_bin";
    return std::nullopt;
}

}

Contents contentsOf(const std::vector<std::wstring>& paths, const web::Call& call) {
    Contents contents;
    auto ordered = paths;
    std::ranges::sort(ordered, {}, &std::wstring::size);
    for (const auto& path : ordered)
        if (std::ranges::none_of(contents.roots, [&](const auto& root) { return inside(path, root); })) contents.roots.push_back(path);
    Meter meter(call, 0);
    const auto add = [&](const std::wstring& path, const Entry& entry) {
        web::stopIfAsked(call);
        if (contents.targets.size() >= maxItems) throw web::ToolError("files.error.many");
        contents.targets.push_back(targetOf(path, entry));
        if (entry.folder()) ++contents.folders;
        else ++contents.files, contents.bytes += contents.targets.back().size;
        meter.at(path);
        meter.add(1);
    };
    for (const auto& root : contents.roots) {
        const auto entry = describe(root);
        if (const auto problem = problemOf(root, entry)) {
            contents.problems.push_back(failureOf(root, web::ToolError(*problem)));
            continue;
        }
        add(root, *entry);
        std::vector<std::wstring> stack;
        if (entry->folder()) stack.push_back(root);
        while (!stack.empty()) {
            const auto folder = std::move(stack.back());
            stack.pop_back();
            std::vector<Entry> entries;
            if (const auto code = listFolder(folder, entries)) {
                contents.problems.push_back(failureOf(folder, code));
                continue;
            }
            for (const auto& child : entries) {
                const auto path = joined(folder, child.name);
                if (child.folder() || child.link()) add(path, child);
                else if (const auto exact = describe(path)) add(path, *exact);
                if (child.folder() && !child.link()) stack.push_back(path);
            }
        }
    }
    std::ranges::sort(contents.targets, {}, &Target::path);
    return contents;
}

}
