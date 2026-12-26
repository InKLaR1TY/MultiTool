#include "common.h"

#include "shared/paths.h"
#include "shared/strings.h"

#include <algorithm>
#include <map>

namespace mt::files {
namespace {

constexpr std::size_t most = 9999;

std::wstring numbered(std::wstring_view name, std::size_t number, std::size_t digits) {
    auto text = std::to_wstring(number);
    if (text.size() < digits) text.insert(0, digits - text.size(), L'0');
    return std::wstring(name) + L"." + text;
}

Json split(const Json& input, web::Call& call) {
    const auto path = pathFrom(input["path"]);
    const auto entry = describe(path);
    if (!entry) fail(ERROR_FILE_NOT_FOUND, path);
    if (entry->folder()) throw web::ToolError("files.error.not_file");
    const auto folder = input["folder"].asString().empty() ? folderOf(path) : pathFrom(input["folder"]);
    const auto part = static_cast<std::uint64_t>(std::max<std::int64_t>(input["size"].asInt(), 0));
    const auto file = openForReading(path);
    const auto size = sizeOf(file.get(), path);
    if (!part || size <= part) throw web::ToolError("file.split.error.small");
    const auto count = static_cast<std::size_t>((size + part - 1) / part);
    if (count > most) throw web::ToolError("file.split.error.many");
    needSpace(folder, size);
    const auto digits = std::max<std::size_t>(3, std::to_wstring(count).size());
    const auto sums = joined(folder, entry->name + L".sha256");
    if (input["checksum"].asBool() && exists(sums)) throw web::ToolError("files.error.exists", narrow(nameOf(sums)));
    for (std::size_t i = 1; i <= count; ++i)
        if (const auto name = joined(folder, numbered(entry->name, i, digits)); exists(name)) throw web::ToolError("files.error.exists", narrow(nameOf(name)));
    Hasher hasher("sha256");
    Meter meter(call, size);
    std::vector<std::uint8_t> buffer(1 << 20);
    std::vector<std::unique_ptr<SafeOutput>> outputs;
    std::uint64_t done = 0;
    for (std::size_t i = 1; i <= count; ++i) {
        auto output = std::make_unique<SafeOutput>(joined(folder, numbered(entry->name, i, digits)));
        meter.at(output->target());
        for (auto left = std::min(part, size - done); left;) {
            web::stopIfAsked(call);
            const auto read = readSome(file.get(), std::span(buffer).first(static_cast<std::size_t>(std::min<std::uint64_t>(left, buffer.size()))), path);
            if (!read) throw web::ToolError("files.error.changed");
            hasher.add({buffer.data(), read});
            output->write({buffer.data(), read});
            left -= read, done += read;
            meter.add(read);
        }
        output->close();
        outputs.push_back(std::move(output));
    }
    if (input["checksum"].asBool()) {
        auto output = std::make_unique<SafeOutput>(sums);
        const auto text = "# MultiTool: " + std::to_string(count) + " parts, " + std::to_string(size) + " bytes\n" + hasher.finish() + " *" + narrow(entry->name) + "\n";
        output->write({reinterpret_cast<const std::uint8_t*>(text.data()), text.size()});
        outputs.push_back(std::move(output));
    }
    std::size_t ready = 0;
    try {
        for (; ready < outputs.size(); ++ready) outputs[ready]->commit();
    } catch (const web::ToolError&) {
        for (std::size_t i = 0; i < ready; ++i) outputs[i]->withdraw();
        throw;
    }
    Json::Array made;
    for (const auto& output : outputs) made.emplace_back(narrow(output->target()));
    return Json::Object{{"parts", count}, {"made", std::move(made)}};
}

struct Set {
    std::wstring folder, name;
    std::size_t digits = 3;
    std::map<std::size_t, std::pair<std::wstring, std::uint64_t>> parts;
    std::vector<std::wstring> missing;
    bool uncertain = false, uneven = false;
    std::string sum;
    std::uint64_t size = 0;
};

std::optional<std::size_t> numberOf(std::wstring_view text) {
    if (text.size() < 2 || text.size() > 5 || !std::ranges::all_of(text, [](wchar_t c) { return c >= L'0' && c <= L'9'; })) return std::nullopt;
    return std::stoul(std::wstring(text));
}

Set lookFor(const std::wstring& path) {
    Set set;
    set.folder = folderOf(path);
    const auto file = nameOf(path);
    const auto dot = file.rfind(L'.');
    const auto tail = dot == file.npos ? std::wstring_view() : std::wstring_view(file).substr(dot + 1);
    if (dot == file.npos || (!numberOf(tail) && !equalsIgnoreCase(tail, L"sha256"))) throw web::ToolError("file.join.error.part");
    set.name = file.substr(0, dot);
    std::vector<Entry> entries;
    if (const auto code = listFolder(set.folder, entries)) fail(code, set.folder);
    for (const auto& entry : entries) {
        if (entry.folder() || entry.name.size() <= set.name.size() + 1 || entry.name[set.name.size()] != L'.' || !equalsIgnoreCase(std::wstring_view(entry.name).substr(0, set.name.size()), set.name)) continue;
        const auto digits = std::wstring_view(entry.name).substr(set.name.size() + 1);
        const auto number = numberOf(digits);
        if (!number || (numberOf(tail) && digits.size() != tail.size())) continue;
        set.digits = digits.size();
        set.parts[*number] = {entry.name, entry.size};
        set.size += entry.size;
    }
    std::size_t expected = 0;
    if (const auto text = readFile(std::filesystem::path(extended(joined(set.folder, set.name + L".sha256")))); text && text->size() < 65536) {
        std::uint64_t parts = 0;
        if (sscanf_s(text->c_str(), "# MultiTool: %llu parts", &parts) == 1 && parts <= most) expected = static_cast<std::size_t>(parts);
        for (std::size_t at = 0; at < text->size() && set.sum.empty();) {
            const auto end = std::min(text->find('\n', at), text->size());
            const auto line = text->substr(at, end - at);
            if (line.size() > 64 && line[0] != '#' && std::ranges::all_of(line.substr(0, 64), [](unsigned char c) { return std::isxdigit(c); })) set.sum = asciiLower(line.substr(0, 64));
            at = end + 1;
        }
    }
    if (expected) if (const auto zero = set.parts.find(0); zero != set.parts.end()) {
        if (zero->second.second) throw web::ToolError("file.join.error.zero", narrow(zero->second.first));
        set.parts.erase(zero);
    }
    if (set.parts.empty()) throw web::ToolError("file.join.error.part");
    const auto last = std::max(expected, set.parts.rbegin()->first);
    if (last > most) throw web::ToolError("file.join.error.part");
    for (std::size_t i = set.parts.contains(0) ? 0 : 1; i <= last; ++i) if (!set.parts.contains(i)) set.missing.push_back(numbered(set.name, i, set.digits));
    if (set.parts.size() > 1) {
        const auto first = set.parts.begin()->second.second;
        for (auto part = set.parts.begin(); std::next(part) != set.parts.end(); ++part) if (part->second.second != first) set.uneven = true;
        set.uncertain = !expected && set.parts.rbegin()->second.second == first;
        if (set.parts.rbegin()->second.second > first) set.uneven = true;
    }
    return set;
}

Json find(const Json& input, web::Call&) {
    const auto set = lookFor(pathFrom(input["path"]));
    Json::Array parts, missing;
    for (const auto& [number, part] : set.parts) parts.push_back(Json::Object{{"path", narrow(joined(set.folder, part.first))}, {"number", number}, {"size", part.second}});
    for (const auto& name : set.missing) missing.emplace_back(narrow(name));
    return Json::Object{{"folder", narrow(set.folder)}, {"name", narrow(set.name)}, {"parts", std::move(parts)}, {"missing", std::move(missing)}, {"size", set.size},
        {"uneven", set.uneven}, {"uncertain", set.uncertain}, {"checksum", !set.sum.empty()}, {"exists", exists(joined(set.folder, set.name))}};
}

Json join(const Json& input, web::Call& call) {
    const auto set = lookFor(pathFrom(input["path"]));
    if (!set.missing.empty()) throw web::ToolError("file.join.error.missing", narrow(set.missing.front()));
    const auto target = pathFrom(input["target"]);
    needSpace(folderOf(target), set.size);
    SafeOutput output(target);
    Hasher hasher("sha256");
    Meter meter(call, set.size);
    std::vector<std::uint8_t> buffer(1 << 20);
    for (const auto& [number, part] : set.parts) {
        const auto path = joined(set.folder, part.first);
        const auto file = openForReading(path);
        meter.at(path);
        std::uint64_t done = 0;
        while (const auto count = readSome(file.get(), buffer, path)) {
            web::stopIfAsked(call);
            hasher.add({buffer.data(), count});
            output.write({buffer.data(), count});
            meter.add(count);
            done += count;
        }
        if (done != part.second) throw web::ToolError("files.error.changed", narrow(part.first));
    }
    const auto sum = hasher.finish();
    if (!set.sum.empty() && sum != set.sum) throw web::ToolError("file.join.error.checksum");
    output.commit();
    return Json::Object{{"path", narrow(target)}, {"size", set.size}, {"sha256", sum}, {"checked", !set.sum.empty()}};
}

}

void addSplit(web::Module& module) {
    module.operations["file.split.list"] = listItems;
    module.operations["file.split.run"] = split;
}

void addJoin(web::Module& module) {
    module.operations["file.join.find"] = find;
    module.operations["file.join.run"] = join;
}

}
