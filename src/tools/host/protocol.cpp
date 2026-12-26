#include "protocol.h"
#include "shared/i18n.h"
#include "shared/paths.h"
#include "shared/strings.h"

#include <algorithm>
#include <charconv>
#include <initializer_list>
#include <limits>

namespace mt::tools {
namespace {

constexpr std::int64_t maxId = std::numeric_limits<std::int32_t>::max();

bool text(const Json& value, std::size_t limit) {
    return value.isString() && value.asString().size() <= limit && value.asString().find('\0') == std::string::npos;
}

bool only(const Json& value, std::initializer_list<std::string_view> required, std::initializer_list<std::string_view> optional = {}) {
    if (!value.isObject()) return false;
    for (const auto name : required) if (!value.find(name)) return false;
    return std::ranges::all_of(value.asObject(), [&](const auto& field) {
        return std::ranges::find(required, field.first) != required.end() || std::ranges::find(optional, field.first) != optional.end();
    });
}

bool flag(const Json& value) { return value.isNull() || value.isBool(); }

bool pattern(std::string_view value) {
    return value.starts_with("*.") && value.size() > 2 && value.size() <= 32 &&
        std::ranges::all_of(value.substr(2), [](unsigned char c) { return c == '*' || (c < 128 && std::isalnum(c)); });
}

bool fileTypes(const Json& value) {
    if (value.isNull()) return true;
    return value.isArray() && value.asArray().size() <= 16 && std::ranges::all_of(value.asArray(), [](const Json& type) {
        return only(type, {"title", "patterns"}) && text(type["title"], 128) && type["patterns"].isArray() && !type["patterns"].asArray().empty() &&
            type["patterns"].asArray().size() <= 32 && std::ranges::all_of(type["patterns"].asArray(), [](const Json& item) { return item.isString() && pattern(item.asString()); });
    });
}

bool fileName(const Json& value) {
    if (value.isNull()) return true;
    return text(value, 255) && value.asString().find_first_of("/\\:*?\"<>|") == std::string::npos;
}

bool valid(std::string_view method, const Json& payload) {
    if (method == "getState" || method == "readState" || method == "dropFiles") return only(payload, {});
    if (method == "call") return only(payload, {"operation", "input"}) && text(payload["operation"], 128) && payload["input"].isObject();
    if (method == "cancel") return only(payload, {"call"}) && payload["call"].isInt() && payload["call"].asInt() > 0 && payload["call"].asInt() <= maxId;
    if (method == "copy") return only(payload, {"text"}, {"secret"}) && payload["text"].isString() && flag(payload["secret"]);
    if (method == "chooseFiles") return only(payload, {}, {"folder", "many", "types"}) && flag(payload["folder"]) && flag(payload["many"]) && fileTypes(payload["types"]);
    if (method == "chooseSave") return only(payload, {}, {"name", "types"}) && fileName(payload["name"]) && fileTypes(payload["types"]);
    if (method == "showFile") return only(payload, {"path"}) && usablePath(payload["path"]);
    if (method == "setUnsaved") return only(payload, {"unsaved"}, {"settled"}) && payload["unsaved"].isBool() && flag(payload["settled"]);
    if (method == "writeState") return only(payload, {"state"}) && payload["state"].isObject();
    return false;
}

}

bool usablePath(const Json& value) {
    if (!text(value, 131072)) return false;
    const auto path = utf8ToWide(value.asString());
    return path && !path->empty() && std::filesystem::path(*path).is_absolute();
}

std::optional<Request> decode(std::string_view message) {
    if (message.size() > maxMessage) return std::nullopt;
    auto data = parseJson(message);
    if (!data || !only(*data, {"id", "method", "payload"})) return std::nullopt;
    const auto& id = (*data)["id"];
    const auto& method = (*data)["method"];
    if (!id.isInt() || id.asInt() < 1 || id.asInt() > maxId || !text(method, 32) || !valid(method.asString(), (*data)["payload"])) return std::nullopt;
    return Request{id.asInt(), method.asString(), std::move((*data)["payload"])};
}

std::optional<std::int64_t> messageId(std::string_view message) {
    constexpr std::string_view start = "{\"id\":";
    if (!message.starts_with(start)) return std::nullopt;
    std::int64_t id = 0;
    const auto [end, error] = std::from_chars(message.data() + start.size(), message.data() + message.size(), id);
    return error == std::errc{} && id > 0 && id <= maxId && end != message.data() + message.size() && *end == ',' ? std::optional(id) : std::nullopt;
}

bool allowedOperation(std::string_view tool, std::string_view operation) {
    if (!tool.empty() && sharedEngineOperation(operation)) return true;
    if (tool.empty() || operation.size() <= tool.size() + 1 || operation.size() > 128 || !operation.starts_with(tool) || operation[tool.size()] != '.') return false;
    const auto name = operation.substr(tool.size() + 1);
    return std::ranges::all_of(name, [](char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_'; });
}

bool allowedSave(std::string_view operation, const Json& input, const std::set<std::string>& chosen) {
    if (!operation.starts_with("file.") || !operation.ends_with(".save")) return true;
    return input["path"].isString() && chosen.contains(input["path"].asString());
}

Json success(std::int64_t id, Json data) { return Json::Object{{"id", id}, {"ok", true}, {"data", std::move(data)}}; }

Json failure(std::int64_t id, std::string_view key, std::string_view detail) {
    const auto message = tr(key);
    return Json::Object{{"id", id}, {"ok", false}, {"error", Json::Object{{"key", key}, {"text", message == key ? "" : message}, {"detail", detail}}}};
}

std::filesystem::path stateFile(std::string_view tool) {
    return dataDir() / L"tools" / (utf8ToWide(tool).value_or(L"") + L".json");
}

Json readState(std::string_view tool) {
    const auto file = stateFile(tool);
    std::error_code error;
    if (const auto size = std::filesystem::file_size(file, error); error || size > maxState) return Json::Object{};
    const auto bytes = readFile(file);
    auto data = bytes ? parseJson(*bytes) : std::nullopt;
    return data && data->isObject() ? std::move(*data) : Json(Json::Object{});
}

bool writeState(std::string_view tool, const Json& state, std::string* error) {
    const auto bytes = dumpJson(state);
    if (bytes.size() > maxState) {
        if (error) *error = "tools.error.too_large";
        return false;
    }
    if (writeFileAtomic(stateFile(tool), bytes)) return true;
    if (error) *error = "tools.error.state";
    return false;
}

}
