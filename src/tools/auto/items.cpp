#include "items.h"

#include "shared/ipc.h"
#include "shared/paths.h"
#include "shared/strings.h"

#include <algorithm>

namespace mt::automation {
namespace {

constexpr std::string_view format = "multitool.action";
constexpr std::uintmax_t maxFile = 1024 * 1024;

Json::Array& listOf(Json& root, const std::string& list) {
    auto& value = root[list];
    if (!value.isArray()) value = Json::Array{};
    return value.asArray();
}

auto findItem(Json::Array& items, const std::string& id) {
    return std::ranges::find_if(items, [&](const Json& item) { return item["id"].asString() == id; });
}

void update(const JsonChange& change) {
    if (std::string error; !updateAutomations(change, &error)) throw web::ToolError(error.starts_with("automation.") ? error : "automation.error.save", error.starts_with("automation.") ? "" : error);
    pipeRequest("automations_changed");
}

Json used(const std::string& id) {
    Json::Array titles;
    for (const auto& trigger : loadAutomations().triggers) if (trigger.action == id) titles.emplace_back(trigger.title);
    return titles;
}

Json readShared(const std::filesystem::path& file, const std::string& list) {
    std::error_code error;
    if (const auto size = std::filesystem::file_size(file, error); error || size > maxFile) throw web::ToolError("automation.error.file");
    const auto bytes = readFile(file);
    const auto json = bytes ? parseJson(*bytes) : std::nullopt;
    if (!json || (*json)["format"] != Json(format)) throw web::ToolError("automation.error.file");
    if ((*json)["kind"].asString() != list) throw web::ToolError(list == "chains" ? "automation.error.file_chain" : "automation.error.file_command");
    Json item = (*json)["item"];
    if (!item.isObject()) throw web::ToolError("automation.error.file");
    item["id"] = newUserId();
    return item;
}

}

Automations single(std::string_view list, const Json& item) {
    Json copy = item;
    if (!copy.isObject()) throw web::ToolError("tools.error.input");
    if (copy["id"].asString().empty()) copy["id"] = list == "triggers" ? newTriggerId() : newUserId();
    AutomationProblem problem;
    auto result = readAutomations(Json::Object{{std::string(list), Json::Array{std::move(copy)}}}, &problem);
    if (!result) throw web::ToolError(problem.key);
    return std::move(*result);
}

std::filesystem::path pathField(const Json& input, std::string_view name) {
    const auto path = utf8ToWide(input[name].asString()).value_or(L"");
    if (!isLocalPath(path)) throw web::ToolError("tools.error.input");
    return path;
}

ActionContext sampleContext(const Json& input, ContextKind kind, const web::Call& call) {
    ActionContext context;
    context.kind = kind;
    context.stop = call.stop;
    if (kind == ContextKind::Text) context.text = input["text"].asString();
    if (kind == ContextKind::Files) for (const auto& file : input["files"].asArray()) {
        const auto path = utf8ToWide(file.asString()).value_or(L"");
        if (!std::filesystem::path(path).is_absolute()) throw web::ToolError("tools.error.input");
        context.files.push_back(path);
    }
    return context;
}

void fail(const ActionResult& result) {
    if (result.cancelled) throw web::ToolError("tools.error.cancelled");
    throw web::ToolError(result.errorKey.empty() ? "tools.error.failed" : result.errorKey, result.errorDetail);
}

void addItemOperations(web::Module& module, const ItemKind& kind) {
    const auto add = [&](const char* verb, web::Operation operation) { module.operations[kind.page + "." + verb] = std::move(operation); };
    add("save", [kind](const Json& input, web::Call&) -> Json {
        Json item = input["item"];
        kind.check(item);
        const auto id = item["id"].asString();
        if (id.empty()) item["id"] = kind.newId();
        bool gone = false;
        update([&](Json& root) {
            auto& items = listOf(root, kind.list);
            const auto found = findItem(items, id);
            gone = !id.empty() && input["change"].asBool() && found == items.end();
            if (gone) return;
            if (!id.empty() && found != items.end()) *found = item;
            else items.push_back(item);
        });
        if (gone) throw web::ToolError("automation.error.gone");
        return item;
    });
    add("remove", [kind](const Json& input, web::Call&) -> Json {
        const auto id = input["id"].asString();
        Json removed;
        std::int64_t index = 0;
        update([&](Json& root) {
            auto& items = listOf(root, kind.list);
            const auto found = findItem(items, id);
            if (found == items.end()) return;
            index = found - items.begin();
            removed = std::move(*found);
            items.erase(found);
        });
        return Json::Object{{"item", std::move(removed)}, {"index", index}, {"triggers", used(id)}};
    });
    add("restore", [kind](const Json& input, web::Call&) -> Json {
        const Json item = input["item"];
        kind.check(item);
        update([&](Json& root) {
            auto& items = listOf(root, kind.list);
            if (findItem(items, item["id"].asString()) != items.end()) return;
            const auto index = std::clamp<std::int64_t>(input["index"].asInt(), 0, std::ssize(items));
            items.insert(items.begin() + index, item);
        });
        return {};
    });
    add("export", [kind](const Json& input, web::Call&) -> Json {
        const auto path = pathField(input, "path");
        Json item = input["item"];
        single(kind.list, item);
        std::erase_if(item.asObject(), [](const auto& field) { return field.first == "id"; });
        std::string error;
        if (!writeFileAtomic(path, dumpJson(Json::Object{{"format", format}, {"version", 1}, {"kind", kind.list}, {"item", std::move(item)}}, 2), &error))
            throw web::ToolError("automation.error.save", error);
        return {};
    });
    add("import", [kind](const Json& input, web::Call&) -> Json {
        Json item = readShared(pathField(input, "path"), kind.list);
        single(kind.list, item);
        std::erase_if(item.asObject(), [](const auto& field) { return field.first == "id"; });
        return item;
    });
}

}
