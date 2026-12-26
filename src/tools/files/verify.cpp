#include "names.h"

#include "shared/paths.h"
#include "shared/strings.h"

#include <algorithm>
#include <map>
#include <set>

namespace mt::files {
namespace {

std::map<std::string, std::string> sums(const std::wstring& path, const std::set<std::string>& algorithms, Meter& meter, const web::Call& call) {
    const auto file = openForReading(path);
    meter.at(path);
    std::map<std::string, std::unique_ptr<Hasher>> hashers;
    for (const auto& name : algorithms) hashers[name] = std::make_unique<Hasher>(name);
    std::vector<std::uint8_t> buffer(1 << 20);
    while (const auto count = readSome(file.get(), buffer, path)) {
        web::stopIfAsked(call);
        for (auto& [name, hasher] : hashers) hasher->add({buffer.data(), count});
        meter.add(count);
    }
    std::map<std::string, std::string> result;
    for (auto& [name, hasher] : hashers) result[name] = hasher->finish();
    return result;
}

std::string algorithmFor(std::size_t digits) {
    switch (digits) {
    case 32: return "md5";
    case 40: return "sha1";
    case 64: return "sha256";
    case 96: return "sha384";
    case 128: return "sha512";
    default: return {};
    }
}

bool allHex(std::string_view text) { return std::ranges::all_of(text, [](unsigned char c) { return std::isxdigit(c); }); }

struct Expected { std::string algorithm, sum, name; };

std::string trimmed(std::string_view text) {
    const auto first = text.find_first_not_of(" \t\r");
    return first == text.npos ? std::string() : std::string(text.substr(first, text.find_last_not_of(" \t\r") - first + 1));
}

std::string decoded(std::string text) {
    const auto unit = [&](std::size_t at, bool big) { return static_cast<wchar_t>(static_cast<unsigned char>(text[at + big]) | (static_cast<unsigned char>(text[at + !big]) << 8)); };
    if (text.starts_with("\xFF\xFE") || text.starts_with("\xFE\xFF")) {
        const bool big = text[0] == '\xFE';
        std::wstring wideText(text.size() / 2 - 1, L'\0');
        for (std::size_t i = 0; i < wideText.size(); ++i) wideText[i] = unit(2 * i + 2, big);
        return narrow(wideText);
    }
    if (text.starts_with("\xEF\xBB\xBF")) text.erase(0, 3);
    if (text.empty() || utf8ToWide(text)) return text;
    const auto size = MultiByteToWideChar(CP_ACP, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
    std::wstring wideText(static_cast<std::size_t>(std::max(0, size)), L'\0');
    MultiByteToWideChar(CP_ACP, 0, text.data(), static_cast<int>(text.size()), wideText.data(), size);
    return narrow(wideText);
}

std::optional<std::wstring> placeOf(const std::wstring& folder, const std::string& text) {
    const auto exact = utf8ToWide(text);
    if (!exact || exact->empty() || exact->find(L'\0') != exact->npos) return std::nullopt;
    auto name = *exact;
    std::ranges::replace(name, L'/', L'\\');
    if (name[0] == L'\\') return std::nullopt;
    auto path = folder;
    for (std::size_t at = 0; at <= name.size();) {
        const auto end = std::min(name.find(L'\\', at), name.size());
        const auto part = name.substr(at, end - at);
        at = end + 1;
        if (part == L".") continue;
        const auto problem = nameProblem(part);
        if (!problem.empty() && (problem != "ending" || part == L"..")) return std::nullopt;
        path = joined(path, part);
        if (const auto entry = describe(path); entry && entry->link()) return std::nullopt;
    }
    return path == folder ? std::nullopt : std::optional(path);
}

std::vector<Expected> readList(const std::wstring& path, const web::Call& call) {
    const auto entry = describe(path);
    if (!entry) fail(ERROR_FILE_NOT_FOUND, path);
    if (entry->size > 64 * 1024 * 1024) throw web::ToolError("file.verify.error.list");
    const auto file = openForReading(path);
    std::string text(static_cast<std::size_t>(entry->size), '\0');
    text.resize(readSome(file.get(), {reinterpret_cast<std::uint8_t*>(text.data()), text.size()}, path));
    text = decoded(std::move(text));
    auto own = nameOf(path);
    own.resize(std::min(own.size(), own.rfind(L'.')));
    std::vector<Expected> list;
    for (std::size_t at = 0; at < text.size();) {
        web::stopIfAsked(call);
        const auto end = std::min(text.find('\n', at), text.size());
        const auto line = trimmed(std::string_view(text).substr(at, end - at));
        at = end + 1;
        if (line.empty() || line[0] == '#' || line[0] == ';') continue;
        const auto space = std::min(line.find_first_of(" \t"), line.size());
        const auto sum = line.substr(0, space);
        const auto named = line.find(" (");
        const auto equals = line.rfind(") = ");
        if (allHex(sum) && !algorithmFor(sum.size()).empty()) {
            auto name = trimmed(std::string_view(line).substr(space));
            if (name.starts_with('*')) name.erase(0, 1);
            list.push_back({algorithmFor(sum.size()), asciiLower(sum), name.empty() ? narrow(own) : name});
        } else if (named != line.npos && equals != line.npos && named + 2 <= equals && allHex(std::string_view(line).substr(equals + 4))) {
            const auto value = line.substr(equals + 4);
            if (!algorithmFor(value.size()).empty()) list.push_back({algorithmFor(value.size()), asciiLower(value), line.substr(named + 2, equals - named - 2)});
        }
        if (list.size() > maxItems) throw web::ToolError("files.error.many");
    }
    if (list.empty()) throw web::ToolError("file.verify.error.list");
    return list;
}

Json hash(const Json& input, web::Call& call) {
    std::set<std::string> algorithms;
    for (const auto& item : input["algorithms"].asArray()) algorithms.insert(item.asString());
    if (algorithms.empty()) throw web::ToolError("tools.error.input");
    Skipped skipped;
    auto files = collect(Json::Object{{"paths", input["paths"]}, {"contents", "all"}}, skipped, call);
    std::uint64_t total = 0;
    for (const auto& file : files) total += file.entry.size;
    Meter meter(call, total);
    Json::Array items;
    for (const auto& file : files) {
        try {
            Json::Object found;
            for (auto& [name, value] : sums(file.path, algorithms, meter, call)) found.emplace_back(name, value);
            items.push_back(Json::Object{{"path", narrow(file.path)}, {"size", file.entry.size}, {"sums", std::move(found)}});
        } catch (const web::ToolError& error) {
            if (error.key == "tools.error.cancelled") throw;
            auto problem = failureOf(file.path, error);
            problem.asObject().emplace_back("size", file.entry.size);
            items.push_back(std::move(problem));
        }
    }
    return Json::Object{{"items", std::move(items)}, {"skipped", skipped.json()}};
}

Json check(const Json& input, web::Call& call) {
    const auto list = pathFrom(input["list"]);
    const auto expected = readList(list, call);
    std::vector<std::optional<std::wstring>> paths;
    std::uint64_t total = 0;
    for (const auto& item : expected) {
        web::stopIfAsked(call);
        paths.push_back(placeOf(folderOf(list), item.name));
        if (const auto entry = paths.back() ? describe(*paths.back()) : std::nullopt) total += entry->size;
    }
    Meter meter(call, total);
    Json::Array items;
    for (std::size_t i = 0; i < expected.size(); ++i) {
        const auto& [algorithm, sum, name] = expected[i];
        Json::Object item{{"path", paths[i] ? narrow(*paths[i]) : name}, {"algorithm", algorithm}, {"expected", sum}};
        if (!paths[i]) {
            item.emplace_back("state", "refused");
            item.emplace_back("key", "file.verify.error.outside");
            items.push_back(std::move(item));
            continue;
        }
        try {
            const auto got = sums(*paths[i], {algorithm}, meter, call).at(algorithm);
            item.emplace_back("sum", got);
            item.emplace_back("state", got == sum ? "same" : "different");
        } catch (const web::ToolError& error) {
            if (error.key == "tools.error.cancelled") throw;
            item.emplace_back("state", error.key == "tools.error.path" ? "missing" : "failed");
            item.emplace_back("key", error.key);
        }
        items.push_back(std::move(item));
    }
    return Json::Object{{"items", std::move(items)}};
}

Json compare(const Json& input, web::Call& call) {
    const auto left = pathFrom(input["left"]), right = pathFrom(input["right"]);
    const auto a = describe(left), b = describe(right);
    if (!a) fail(ERROR_FILE_NOT_FOUND, left);
    if (!b) fail(ERROR_FILE_NOT_FOUND, right);
    if (a->folder() != b->folder()) throw web::ToolError("file.verify.error.kinds");
    Json::Array items;
    if (!a->folder()) {
        Meter meter(call, std::min(a->size, b->size));
        const auto at = difference(left, right, meter, call);
        items.push_back(Json::Object{{"name", narrow(a->name)}, {"state", at < 0 ? "same" : "different"}, {"at", at}, {"left", a->size}, {"right", b->size}});
        return Json::Object{{"folders", false}, {"same", at < 0 ? 1 : 0}, {"items", std::move(items)}, {"skipped", Skipped().json()}};
    }
    if (inside(left, right) || inside(right, left)) throw web::ToolError("file.verify.error.nested");
    Skipped skipped;
    using List = std::map<std::wstring, std::pair<std::wstring, std::uint64_t>>;
    const auto read = [&](const std::wstring& root) {
        List list;
        Meter meter(call, 0);
        Walk options{.care = Care::Read};
        options.visit = [&](const std::wstring& folder, const std::vector<Entry>& entries) {
            meter.at(folder);
            meter.add(entries.size());
            for (const auto& entry : entries) {
                const auto path = joined(folder, entry.name);
                const auto name = path.substr(root.size() + (root.back() == L'\\' ? 0 : 1));
                if (entry.folder()) continue;
                if (entry.cloud()) skipped.add(path, "cloud");
                else list[folded(name)] = {name, entry.size};
            }
        };
        walk({root}, options, skipped, call);
        return list;
    };
    const auto one = read(left), two = read(right);
    std::uint64_t total = 0;
    for (const auto& [key, file] : one) if (const auto other = two.find(key); other != two.end() && other->second.second == file.second) total += file.second;
    Meter meter(call, total);
    std::size_t same = 0;
    for (const auto& [key, file] : one) {
        const auto other = two.find(key);
        if (other == two.end()) {
            items.push_back(Json::Object{{"name", narrow(file.first)}, {"state", "left"}, {"left", file.second}});
            continue;
        }
        Json::Object item{{"name", narrow(file.first)}, {"left", file.second}, {"right", other->second.second}};
        if (file.second != other->second.second) item.emplace_back("state", "different");
        else {
            try {
                const auto at = difference(joined(left, file.first), joined(right, other->second.first), meter, call);
                if (at < 0) {
                    ++same;
                    continue;
                }
                item.emplace_back("state", "different");
                item.emplace_back("at", at);
            } catch (const web::ToolError& error) {
                if (error.key == "tools.error.cancelled") throw;
                item.emplace_back("state", "failed");
                item.emplace_back("key", error.key);
            }
        }
        items.push_back(std::move(item));
    }
    for (const auto& [key, file] : two) if (!one.contains(key)) items.push_back(Json::Object{{"name", narrow(file.first)}, {"state", "right"}, {"right", file.second}});
    return Json::Object{{"folders", true}, {"same", same}, {"items", std::move(items)}, {"skipped", skipped.json()}};
}

}

void addVerify(web::Module& module) {
    module.operations["file.verify.hash"] = hash;
    module.operations["file.verify.check"] = check;
    module.operations["file.verify.compare"] = compare;
    addSave(module, "file.verify");
}

}
