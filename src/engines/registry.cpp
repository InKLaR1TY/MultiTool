#include "engines.h"
#include "shared/paths.h"
#include "shared/strings.h"

#include <algorithm>

namespace mt {
namespace {

bool plainId(std::string_view id) {
    return !id.empty() && id.size() <= 64 && std::ranges::all_of(id, [](char ch) {
        return (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '-' || ch == '_';
    });
}

bool hexDigest(std::string_view value) {
    return value.size() == 64 && std::ranges::all_of(value, [](char ch) {
        return (ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f');
    });
}

std::optional<std::filesystem::path> relativeFile(std::string_view value) {
    const auto wide = utf8ToWide(value);
    if (!wide || wide->empty() || wide->find_first_of(L":*?\"<>|") != std::wstring::npos) return std::nullopt;
    if (wide->front() == L'/' || wide->front() == L'\\') return std::nullopt;
    std::filesystem::path path(*wide);
    for (const auto& part : path) {
        if (part == L".." || part == L".") return std::nullopt;
    }
    return path.make_preferred();
}

std::optional<std::wstring> optionalText(const Json& entry, std::string_view key) {
    const auto* value = entry.find(key);
    if (!value || value->isNull()) return std::wstring{};
    if (!value->isString()) return std::nullopt;
    return utf8ToWide(value->asString());
}

std::optional<std::vector<std::wstring>> textList(const Json& value) {
    if (!value.isArray()) return std::nullopt;
    std::vector<std::wstring> items;
    for (const auto& item : value.asArray()) {
        if (!item.isString()) return std::nullopt;
        auto text = utf8ToWide(item.asString());
        if (!text || text->find(L'\0') != std::wstring::npos) return std::nullopt;
        items.push_back(std::move(*text));
    }
    return items;
}

std::optional<EngineInfo> readEngine(const Json& entry, std::string& error) {
    EngineInfo info;
    info.id = entry["id"].asString();
    error = "engines.invalid_entry: " + info.id;
    if (!plainId(info.id)) return std::nullopt;
    info.name = entry["name"].asString();
    info.kind = entry["kind"].asString();
    info.version = entry["version"].asString();
    if (info.name.empty() || info.version.empty()) return std::nullopt;
    if (info.kind != "program" && info.kind != "library" && info.kind != "model" && info.kind != "source") return std::nullopt;
    for (const auto& [key, target] : {std::pair{"url", &info.url}, std::pair{"sha256", &info.sha256},
             std::pair{"license", &info.license}, std::pair{"archive", &info.archive}}) {
        const auto* value = entry.find(key);
        if (value && !value->isNull() && !value->isString()) return std::nullopt;
        if (value) *target = value->asString();
    }
    if (!info.sha256.empty() && !hexDigest(info.sha256)) return std::nullopt;
    if (!info.url.empty() && !info.url.starts_with("https://")) return std::nullopt;
    if (const auto* size = entry.find("sizeBytes"); size && !size->isNull()) {
        if (!size->isInt() || size->asInt() < 0) return std::nullopt;
        info.sizeBytes = static_cast<std::uint64_t>(size->asInt());
    }
    if (const auto* file = entry.find("file"); file && !file->isNull()) {
        const auto path = file->isString() ? relativeFile(file->asString()) : std::nullopt;
        if (!path) return std::nullopt;
        info.file = *path;
    }
    const auto pathName = optionalText(entry, "pathName");
    if (!pathName || pathName->find_first_of(L"\\/:*?\"<>|") != std::wstring::npos) return std::nullopt;
    info.pathName = *pathName;
    if (const auto* known = entry.find("known")) {
        auto items = textList(*known);
        if (!items) return std::nullopt;
        info.known = std::move(*items);
    }
    if (const auto* args = entry.find("versionArgs")) {
        auto items = textList(*args);
        if (!items) return std::nullopt;
        info.versionArgs = std::move(*items);
    }
    if (const auto* prefix = entry.find("versionPrefix"); prefix && !prefix->isString()) return std::nullopt;
    info.versionPrefix = entry["versionPrefix"].asString();
    error.clear();
    return info;
}

}

std::optional<std::vector<EngineInfo>> loadEngines(std::string_view json, std::string* error) {
    std::string detail;
    const auto fail = [&](std::string reason) -> std::optional<std::vector<EngineInfo>> {
        if (error) *error = std::move(reason);
        return std::nullopt;
    };
    if (json.starts_with("\xEF\xBB\xBF")) json.remove_prefix(3);
    const auto data = parseJson(json, &detail);
    if (!data) return fail("engines.parse: " + detail);
    if ((*data)["version"].asInt() != 1 || !(*data)["engines"].isArray()) return fail("engines.format");
    std::vector<EngineInfo> engines;
    for (const auto& entry : (*data)["engines"].asArray()) {
        auto info = readEngine(entry, detail);
        if (!info) return fail(detail);
        if (std::ranges::find(engines, info->id, &EngineInfo::id) != engines.end()) return fail("engines.duplicate: " + info->id);
        engines.push_back(std::move(*info));
    }
    if (error) error->clear();
    return engines;
}

const std::vector<EngineInfo>& engineRegistry() {
    static const std::vector<EngineInfo> engines = [] {
        try {
            if (const auto text = readFile(assetsDir() / L"engines.json")) {
                if (auto loaded = loadEngines(*text)) return std::move(*loaded);
            }
        } catch (const std::exception&) {
        }
        return std::vector<EngineInfo>{};
    }();
    return engines;
}

const EngineInfo* findEngineInfo(std::string_view id) {
    const auto& engines = engineRegistry();
    const auto it = std::ranges::find(engines, id, &EngineInfo::id);
    return it == engines.end() ? nullptr : &*it;
}

std::string engineName(std::string_view id) {
    const auto* info = findEngineInfo(id);
    return info ? info->name : std::string(id);
}

}
