#include "alarms.h"

#include <algorithm>

namespace mt::helpers {
namespace {

constexpr std::string_view repeats[] = {"none", "daily", "weekdays", "weekly", "monthly", "yearly"};

Json* reminder(Store& store, const Json& input) {
    auto* found = store.find(input["id"].asString());
    return found && (*found)["kind"].asString() == "reminder" ? found : nullptr;
}

void schedule(Json& item, const std::string& start, std::string_view repeat) {
    if (!readLocal(start) || std::ranges::find(repeats, repeat) == std::end(repeats)) throw web::ToolError("tools.error.input");
    const auto at = nextTime(start, repeat, unixNow(), localZone());
    if (!at) throw web::ToolError("passed");
    place(item, *at, localZone());
    item["fixed"] = false;
    item["start"] = start;
    item["repeat"] = repeat;
    item["done"] = 0;
}

}

void addReminders(web::Module& module) {
    const auto add = [&](const char* verb, Change change) { module.operations[std::string("help.reminders.") + verb] = alarmOperation("reminder", std::move(change)); };
    add("list", nullptr);
    add("save", [](Store& store, const Json& input) {
        const auto& text = textField(input, "text", 4000);
        if (text.find_first_not_of(" \t\r\n") == std::string::npos) throw web::ToolError("tools.error.input");
        auto* item = reminder(store, input);
        if (!item && !input["id"].asString().empty()) throw web::ToolError("gone");
        Json next = item ? *item : Json(Json::Object{{"id", newId()}, {"at", 0}, {"kind", "reminder"}});
        next["text"] = text;
        schedule(next, textField(input, "start", 32), textField(input, "repeat", 16));
        if (item) *item = std::move(next);
        else store.items().push_back(std::move(next));
    });
    add("snooze", [](Store& store, const Json& input) {
        auto* item = reminder(store, input);
        const auto minutes = input["minutes"].asInt();
        if (!item) throw web::ToolError("gone");
        if (minutes < 1 || minutes > 7 * 24 * 60) throw web::ToolError("tools.error.input");
        Json next = *item;
        schedule(next, writeLocal(unixNow() + minutes * 60, localZone()), "none");
        next["fixed"] = true;
        if ((*item)["at"].asInt() <= 0) {
            *item = std::move(next);
            return;
        }
        next["id"] = newId();
        store.items().push_back(std::move(next));
    });
    add("remove", [](Store& store, const Json& input) {
        const auto id = input["id"].asString();
        std::erase_if(store.items(), [&](const Json& item) { return item["id"].asString() == id && item["kind"].asString() == "reminder"; });
    });
}

}
