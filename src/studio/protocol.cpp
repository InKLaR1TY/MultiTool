#include "protocol.h"
#include "settings.h"
#include "strings.h"

#include <windows.h>

#include <algorithm>
#include <filesystem>
#include <charconv>
#include <set>

namespace mt::studio {
namespace {

constexpr std::initializer_list<std::string_view> menuNames = {"none", "text", "files", "tray"};

bool oneOf(std::string_view value, std::initializer_list<std::string_view> choices) {
    return std::ranges::find(choices, value) != choices.end();
}

bool string(const Json& value, std::size_t limit) {
    return value.isString() && value.asString().size() <= limit && value.asString().find('\0') == std::string::npos;
}

bool token(const Json& value) {
    return string(value, 128) && !value.asString().empty() &&
        std::ranges::all_of(value.asString(), [](unsigned char ch) {
            return std::isalnum(ch) || ch == '.' || ch == '_' || ch == '-';
        });
}

bool exe(std::string_view value) {
    return value.size() > 4 && value.size() <= 260 &&
        value.find_first_of("/\\:*?\"><|") == std::string_view::npos &&
        std::ranges::none_of(value, [](unsigned char ch) { return ch < 32; }) &&
        _stricmp(std::string(value.substr(value.size() - 4)).c_str(), ".exe") == 0;
}

bool integer(const Json& value, int low, int high) {
    return value.isInt() && value.asInt() >= low && value.asInt() <= high;
}

template<class Predicate>
bool list(const Json& value, Predicate predicate, std::size_t limit = 256) {
    return value.isArray() && value.asArray().size() <= limit && std::ranges::all_of(value.asArray(), predicate);
}

bool paramData(const Json& value, int depth = 0) {
    if (depth > 4) return false;
    if (value.isString()) return string(value, 4096);
    if (value.isArray()) return list(value, [depth](const Json& child) { return paramData(child, depth + 1); }, 64);
    if (value.isObject()) return value.asObject().size() <= 64 &&
        std::ranges::all_of(value.asObject(), [depth](const auto& field) {
            return token(Json(field.first)) && paramData(field.second, depth + 1);
        });
    return true;
}

bool params(const Json& value) {
    return value.isObject() && paramData(value);
}

bool processes(const Json& value) {
    return list(value, [](const Json& item) { return item.isString() && exe(item.asString()); });
}

bool hotkey(std::string_view value) {
    return value.empty() || oneOf(value, {"DoubleCtrl", "DoubleShift", "DoubleAlt"}) || parseHotkey(value).has_value();
}

template<int Low, int High>
bool within(const Json& value) { return integer(value, Low, High); }

bool flag(const Json& value) { return value.isBool(); }

bool color(const Json& value) {
    const auto& code = value.asString();
    return code.size() == 7 && code.front() == '#' &&
        std::ranges::all_of(code.substr(1), [](unsigned char ch) { return std::isxdigit(ch); });
}

bool menuStyle(const Json& value) { return oneOf(value.asString(), {"radial", "list", "grid"}); }

bool density(const Json& value) {
    return value.isNumber() && (value.asDouble() == .85 || value.asDouble() == 1 || value.asDouble() == 1.15);
}

bool enginePath(const Json& value) {
    if (!string(value, 4096)) return false;
    const auto path = utf8ToWide(value.asString());
    return path && (path->empty() || isEnginePath(*path));
}

bool folderPath(const Json& value) {
    if (!string(value, 4096)) return false;
    const auto path = utf8ToWide(value.asString());
    return path && (path->empty() || std::filesystem::path(*path).is_absolute());
}

struct Field {
    std::string_view path;
    bool (*valid)(const Json&);
};

constexpr Field settingFields[] = {
    {"version", within<1, 1>},
    {"language", [](const Json& value) { return oneOf(value.asString(), {"system", "ru", "en"}); }},
    {"autostart", flag}, {"firstRunDone", flag}, {"shellMenu", flag}, {"shellMenuModern", flag},
    {"theme.mode", [](const Json& value) { return oneOf(value.asString(), {"purple-light", "purple-dark", "system"}); }},
    {"theme.accent", color}, {"theme.density", density}, {"theme.radius", within<0, 16>},
    {"theme.fontSize", within<12, 16>}, {"theme.animations", flag},
    {"theme.dark.background", color}, {"theme.dark.surface", color}, {"theme.dark.text", color},
    {"theme.light.background", color}, {"theme.light.surface", color}, {"theme.light.text", color},
    {"menu.styleHold", menuStyle}, {"menu.styleClick", menuStyle}, {"menu.styleTray", menuStyle},
    {"menu.labels", flag}, {"menu.icons", flag}, {"menu.compatibility", flag},
    {"menu.innerRadius", within<24, 60>}, {"menu.ringWidth", within<56, 110>},
    {"menu.outerRingWidth", within<50, 100>}, {"menu.maxPerRing", within<4, 12>},
    {"gesture.enabled", flag}, {"gesture.instantIn", processes}, {"gesture.exclude", processes},
    {"gesture.button", [](const Json& value) { return oneOf(value.asString(), {"middle", "x1", "x2"}); }},
    {"gesture.holdMs", within<100, 500>}, {"gesture.moveTolerance", within<2, 20>},
    {"doubleTapMs", within<200, 500>},
    {"hotkeys.*", [](const Json& value) { return string(value, 64) && hotkey(value.asString()); }},
    {"disabledActions", [](const Json& value) { return list(value, token); }},
    {"text.exclude", processes}, {"text.autoExclude", processes}, {"text.autoLayout", flag}, {"media.folder", folderPath},
    {"engines.ffmpeg", enginePath},
    {"screen.folder", folderPath}, {"screen.recordFolder", folderPath},
    {"screen.format", [](const Json& value) { return oneOf(value.asString(), {"png", "jpg"}); }},
    {"screen.colorFormat", [](const Json& value) { return oneOf(value.asString(), {"hex", "rgb", "hsl", "hsv", "cmyk"}); }},
    {"screen.cursor", flag}, {"screen.recordCursor", flag}, {"screen.fps", within<5, 60>},
    {"clipboard.enabled", flag}, {"clipboard.paused", flag}, {"clipboard.images", flag}, {"clipboard.files", flag},
    {"clipboard.items", within<20, 2000>}, {"clipboard.days", within<1, 365>}, {"clipboard.megabytes", within<10, 2000>},
    {"clipboard.exclude", processes},
    {"actionParams.*", params},
    {"converter.destination", [](const Json& value) { return oneOf(value.asString(), {"adjacent", "folder"}); }},
    {"converter.folder", [](const Json& value) { return string(value, 4096); }},
    {"converter.rememberFormat", flag}
};

const Field* findField(std::string_view path) {
    const auto found = std::ranges::find(settingFields, path, &Field::path);
    return found == std::end(settingFields) ? nullptr : found;
}

bool isSection(std::string_view path) {
    return std::ranges::any_of(settingFields, [&](const Field& field) {
        return field.path.size() > path.size() && field.path.starts_with(path) && field.path[path.size()] == '.';
    });
}

bool repair(Json& value, const std::string& section, bool keepUnknown) {
    constexpr std::size_t mapLimit = 256;
    const auto* entryField = findField(section + '*');
    Json::Object kept;
    bool clean = true;
    for (auto& [key, item] : value.asObject()) {
        const bool plain = key.find('.') == std::string::npos;
        const auto path = section + key;
        const auto* field = entryField ? entryField : plain ? findField(path) : nullptr;
        bool valid = keepUnknown;
        if (field) valid = field->valid(item) && (!entryField || (token(Json(key)) && kept.size() < mapLimit));
        else if (plain && isSection(path)) {
            valid = item.isObject();
            if (valid) clean = repair(item, path + '.', keepUnknown) && clean;
        }
        if (valid) kept.emplace_back(std::move(key), std::move(item));
        else clean = false;
    }
    value = std::move(kept);
    return clean;
}

bool node(const Json& value, int depth, std::set<std::string>& ids) {
    if (!value.isObject()) return false;
    if (depth && (!token(value["id"]) || !ids.insert(value["id"].asString()).second)) return false;
    for (const auto& [key, field] : value.asObject()) {
        if (key == "children") {
            if (depth == 3) {
                if (!field.isArray() || !field.asArray().empty()) return false;
            } else if (!list(field, [&](const Json& item) { return node(item, depth + 1, ids); }, 128)) return false;
        } else if (key == "params") {
            if (!params(field)) return false;
        } else if (key == "titleKey") {
            if (!string(field, 256)) return false;
        } else if (oneOf(key, {"id", "icon", "action", "dynamic"})) {
            if (!token(field)) return false;
        }
    }
    return ids.size() <= 512;
}

bool context(const Json& value) {
    std::set<std::string> ids;
    if (value.isArray()) return list(value, [&](const Json& item) { return node(item, 1, ids); }, 128);
    return value.find("children") && node(value, 0, ids);
}

bool menuContexts(const Json& value, bool overrides) {
    if (!value.isObject()) return false;
    return std::ranges::all_of(value.asObject(), [overrides](const auto& item) {
        return overrides ? exe(item.first) && menuContexts(item.second, false) :
            !oneOf(item.first, menuNames) || context(item.second);
    });
}

bool fields(const Json& value, std::initializer_list<std::string_view> names) {
    return value.isObject() && value.asObject().size() == names.size() &&
        std::ranges::all_of(names, [&](auto name) { return value.find(name) != nullptr; });
}

bool knownSettings(const Json& value) {
    auto copy = value;
    return repair(copy, {}, false);
}

bool moduleNames(const Json& value) {
    return value.isArray() && value.asArray().size() <= 1024 && std::ranges::all_of(value.asArray(), [](const Json& id) { return token(id); });
}

bool payloadValid(std::string_view method, const Json& value) {
    if (method == "getState" || method == "exportAll" || method == "getModules" || method == "chooseHome") return fields(value, {});
    if (method == "changeEngine") return fields(value, {"id", "remove"}) && token(value["id"]) && value["remove"].isBool();
    if (method == "measureModules") return fields(value, {"selected"}) && moduleNames(value["selected"]);
    if (method == "applyModules") return fields(value, {"selected", "download"}) && value["download"].isBool() && moduleNames(value["selected"]);
    if (method == "moveHome") return fields(value, {"folder"}) && string(value["folder"], 32000) && isLocalPath(utf8ToWide(value["folder"].asString()).value_or(L""));
    if (method == "importAll") return fields(value, {}) || (fields(value, {"confirm"}) && integer(value["confirm"], 1, INT_MAX));
    if (method == "saveSettings") return fields(value, {"patch"}) && value["patch"].isObject() && knownSettings(value["patch"]) &&
        !value["patch"].find("autostart") && !value["patch"].find("shellMenu") && !value["patch"].find("shellMenuModern");
    if (method == "saveMenus") return fields(value, {"menus", "revision"}) && validMenus(value["menus"]) &&
        string(value["revision"], 64) && !value["revision"].asString().empty();
    if (method == "setShellMenu" || method == "setAutostart" || method == "setModernMenu") return fields(value, {"enabled"}) && value["enabled"].isBool();
    if (method == "testHotkey") return fields(value, {"action", "key"}) && token(value["action"]) &&
        string(value["key"], 64) && hotkey(value["key"].asString());
    if (method == "openDataFolder") return fields(value, {"target"}) && oneOf(value["target"].asString(),
        {"data", "home", "program", "logs", "clearLogs", "diagnostics", "ffmpegLicense", "chooseFolder", "chooseFfmpeg", "clearClipboard"});
    if (method == "resetSection") {
        if (fields(value, {"section"})) return oneOf(value["section"].asString(), {"all", "colors"});
        return fields(value, {"section", "context", "process"}) && value["section"].asString() == "menu" &&
            oneOf(value["context"].asString(), {"none", "text", "files", "tray"}) &&
            string(value["process"], 260) && (value["process"].asString().empty() || exe(value["process"].asString()));
    }
    return false;
}

}

bool repairSettings(Json& settings) {
    if (settings.isObject()) return repair(settings, {}, true);
    settings = Json::Object{};
    return false;
}

bool validSettings(const Json& value) {
    if (!value.isObject()) return false;
    auto copy = value;
    return repairSettings(copy);
}

bool validMenus(const Json& value) {
    if (!value.isObject()) return false;
    for (const auto key : menuNames) {
        if (!context(value[key])) return false;
    }
    return value.asObject().size() == (value.find("overrides") ? 5u : 4u) &&
        (!value.find("overrides") || menuContexts(value["overrides"], true));
}

Json knownMenus(const Json& value) {
    Json result = Json::Object{};
    for (const auto& [key, item] : value.asObject()) {
        if (key == "overrides" || oneOf(key, menuNames)) result[key] = item;
    }
    return result;
}

bool usableMenus(const Json& value) {
    return validMenus(knownMenus(value));
}

void replaceMenus(Json& target, const Json& menus) {
    std::erase_if(target.asObject(), [&](const auto& entry) { return entry.first == "overrides" && !menus.find("overrides"); });
    for (const auto& [key, item] : menus.asObject()) target[key] = item;
}

void mergeSettings(Json& target, const Json& patch) {
    for (const auto& [key, value] : patch.asObject()) {
        if (value.isObject()) {
            if (!target[key].isObject()) target[key] = Json::Object{};
            mergeSettings(target[key], value);
        } else target[key] = value;
    }
}

Json makeBundle(const Json& settings, const Json& menus) {
    auto root = settings;
    repairSettings(root);
    return Json::Object{{"version", 1}, {"settings", std::move(root)}, {"menus", menus}};
}

std::optional<Bundle> readBundle(const Json& data, const Json& current, const Json& defaults) {
    if (!data.isObject() || !integer(data["version"], 1, 1) || !data["settings"].isObject() || !usableMenus(data["menus"])) {
        return std::nullopt;
    }
    Bundle result{defaults, data["menus"], {}};
    auto settings = data["settings"];
    const auto drop = [&](std::string_view section, std::initializer_list<std::string_view> keys) {
        auto* values = settings.find(section);
        if (values && values->isObject()) std::erase_if(values->asObject(), [&](const auto& entry) { return oneOf(entry.first, keys); });
    };
    const auto foreign = [&](std::string_view section, std::string_view key) {
        const auto& value = data["settings"][section][key];
        return !value.asString().empty() && value != current[section][key];
    };
    if (foreign("engines", "ffmpeg")) result.dropped.emplace_back("engines.ffmpeg");
    drop("engines", {"ffmpeg"});
    if (foreign("converter", "folder") &&
        !isLocalPath(utf8ToWide(data["settings"]["converter"]["folder"].asString()).value_or(L""))) {
        result.dropped.emplace_back("converter.folder");
        drop("converter", {"folder", "destination"});
    }
    for (const std::string_view key : {"folder", "recordFolder"}) {
        if (!foreign("screen", key) || isLocalPath(utf8ToWide(data["settings"]["screen"][key].asString()).value_or(L""))) continue;
        result.dropped.push_back("screen." + std::string(key));
        drop("screen", {key});
    }
    const bool recording = current["clipboard"]["enabled"].asBool();
    if (data["settings"]["clipboard"]["enabled"].asBool() && !recording) result.dropped.emplace_back("clipboard.enabled");
    drop("clipboard", {"enabled"});
    if (!validSettings(settings)) return std::nullopt;
    mergeSettings(result.settings, settings);
    if (result.settings["clipboard"].isObject()) result.settings["clipboard"]["enabled"] = recording;
    const auto& own = current["engines"]["ffmpeg"];
    result.settings["engines"]["ffmpeg"] = enginePath(own) ? own : Json("");
    return result;
}

std::optional<std::pair<UINT, UINT>> parseHotkey(std::string_view value) {
    UINT mods = 0;
    while (true) {
        const auto split = value.find('+');
        if (split == std::string_view::npos) break;
        const auto part = value.substr(0, split);
        const UINT flag = part == "Ctrl" ? MOD_CONTROL : part == "Alt" ? MOD_ALT :
            part == "Shift" ? MOD_SHIFT : part == "Win" ? MOD_WIN : 0;
        if (!flag || (mods & flag)) return std::nullopt;
        mods |= flag;
        value.remove_prefix(split + 1);
    }
    if (!mods) return std::nullopt;
    if (value.size() == 1 && ((value[0] >= 'A' && value[0] <= 'Z') || (value[0] >= '0' && value[0] <= '9'))) {
        return std::pair{mods, static_cast<UINT>(value[0])};
    }
    if (value.starts_with('F') && value.size() >= 2) {
        int number = 0;
        const auto end = value.data() + value.size();
        const auto parsed = std::from_chars(value.data() + 1, end, number);
        if (parsed.ec == std::errc{} && parsed.ptr == end && number >= 1 && number <= 24 && value[1] != '0') {
            return std::pair{mods, static_cast<UINT>(VK_F1 + number - 1)};
        }
    }
    for (const auto& [name, key] : std::initializer_list<std::pair<std::string_view, UINT>>{
        {"Space", VK_SPACE}, {"Tab", VK_TAB}, {"Enter", VK_RETURN}, {"Escape", VK_ESCAPE},
        {"Delete", VK_DELETE}, {"Insert", VK_INSERT}, {"Home", VK_HOME}, {"End", VK_END},
        {"PageUp", VK_PRIOR}, {"PageDown", VK_NEXT}, {"Left", VK_LEFT}, {"Right", VK_RIGHT},
        {"Up", VK_UP}, {"Down", VK_DOWN}}) {
        if (value == name) return std::pair{mods, key};
    }
    return std::nullopt;
}

std::optional<Request> decode(std::string_view message) {
    if (message.size() > messageLimit) return std::nullopt;
    auto data = parseJson(message);
    if (!data || !fields(*data, {"id", "method", "payload"}) || !integer((*data)["id"], 1, INT_MAX) ||
        !string((*data)["method"], 32) || !payloadValid((*data)["method"].asString(), (*data)["payload"])) return std::nullopt;
    return Request{static_cast<int>((*data)["id"].asInt()), (*data)["method"].asString(), std::move((*data)["payload"])};
}

std::optional<int> messageId(std::string_view message) {
    if (message.size() > messageLimit) {
        constexpr std::string_view start = "{\"id\":";
        if (!message.starts_with(start)) return std::nullopt;
        int id = 0;
        const auto parsed = std::from_chars(message.data() + start.size(), message.data() + message.size(), id);
        return parsed.ec == std::errc{} && id > 0 && *parsed.ptr == ',' ? std::optional(id) : std::nullopt;
    }
    const auto data = parseJson(message);
    if (!data || !data->isObject()) return std::nullopt;
    const auto id = data->find("id");
    if (!id || !integer(*id, 1, INT_MAX)) return std::nullopt;
    return static_cast<int>(id->asInt());
}

std::optional<Json> refusal(std::string_view message) {
    const auto id = messageId(message);
    if (!id) return std::nullopt;
    std::string_view error = "studio.error.schema";
    if (message.size() > messageLimit) error = "studio.error.too_large";
    else {
        const auto data = parseJson(message);
        const auto* engine = (*data)["payload"]["patch"]["engines"].find("ffmpeg");
        if (engine && !enginePath(*engine)) error = "studio.error.engine_path";
    }
    return Json::Object{{"id", *id}, {"ok", false}, {"error", error}, {"detail", ""}};
}

}
