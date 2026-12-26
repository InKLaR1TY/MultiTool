#include "alarms.h"

namespace mt::helpers {
namespace {

constexpr std::int64_t longest = 100 * 60 * 60 - 1;

std::int64_t seconds(const Json& input) {
    const auto value = input["seconds"].asInt();
    if (value < 1 || value > longest) throw web::ToolError("tools.error.input");
    return value;
}

Json& timer(Store& store, const Json& input) {
    auto* found = store.find(input["id"].asString());
    if (!found || (*found)["kind"].asString() != "timer") throw web::ToolError("gone");
    return *found;
}

void run(Json& timer, std::int64_t left) {
    timer["at"] = unixNow() + left;
    timer["left"] = 0;
    timer["done"] = 0;
}

}

void addTimer(web::Module& module) {
    const auto add = [&](const char* name, Change change) { module.operations[std::string("help.timer.") + name] = alarmOperation("timer", std::move(change)); };
    add("list", nullptr);
    add("add", [](Store& store, const Json& input) {
        const auto length = seconds(input);
        Json item = Json::Object{{"id", newId()}, {"at", 0}, {"kind", "timer"}, {"text", textField(input, "text", 400)}, {"length", length}, {"left", 0}, {"done", 0}};
        run(item, length);
        store.items().push_back(std::move(item));
    });
    add("pause", [](Store& store, const Json& input) {
        auto& item = timer(store, input);
        const auto left = item["at"].asInt() - unixNow();
        if (item["at"].asInt() <= 0 || left <= 0) return;
        item["at"] = 0;
        item["left"] = left;
    });
    add("resume", [](Store& store, const Json& input) {
        auto& item = timer(store, input);
        if (item["at"].asInt() <= 0 && item["left"].asInt() > 0) run(item, item["left"].asInt());
    });
    add("restart", [](Store& store, const Json& input) {
        auto& item = timer(store, input);
        run(item, item["length"].asInt());
    });
    add("extend", [](Store& store, const Json& input) {
        auto& item = timer(store, input);
        const auto more = seconds(input);
        const auto now = unixNow();
        if (item["at"].asInt() > now) item["at"] = std::min(item["at"].asInt() + more, now + longest);
        else if (item["left"].asInt() > 0) item["left"] = std::min(item["left"].asInt() + more, longest);
        else run(item, more);
        item["length"] = std::max(item["length"].asInt(), std::max(item["left"].asInt(), item["at"].asInt() - now));
    });
    add("rename", [](Store& store, const Json& input) { timer(store, input)["text"] = textField(input, "text", 400); });
    add("remove", [](Store& store, const Json& input) {
        const auto id = input["id"].asString();
        std::erase_if(store.items(), [&](const Json& item) { return item["id"].asString() == id && item["kind"].asString() == "timer"; });
    });
}

}
