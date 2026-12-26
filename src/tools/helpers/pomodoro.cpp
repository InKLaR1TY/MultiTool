#include "alarms.h"

#include <array>

namespace mt::helpers {
namespace {

constexpr std::string_view name = "pomodoro";
struct Option { const char* name; std::int64_t value, high; };
constexpr std::array options{Option{"work", 25, 180}, Option{"short", 5, 60}, Option{"long", 15, 120}, Option{"every", 4, 12}};

Json& entry(Store& store) {
    if (auto* found = store.find(name)) return *found;
    Json item = Json::Object{{"id", name}, {"at", 0}, {"kind", name}, {"text", ""}, {"left", 0}, {"length", 0}, {"phase", "work"},
        {"finished", 0}, {"today", 0}, {"day", ""}, {"auto", true}};
    for (const auto& option : options) item[option.name] = option.value;
    item["left"] = item["length"] = item["work"].asInt() * 60;
    store.items().push_back(std::move(item));
    return store.items().back();
}

}

void addPomodoro(web::Module& module) {
    const auto add = [&](const char* verb, Change change) { module.operations[std::string("help.pomodoro.") + verb] = alarmOperation(std::string(name), std::move(change)); };
    add("list", nullptr);
    add("start", [](Store& store, const Json&) {
        auto& item = entry(store);
        if (item["at"].asInt() > 0) return;
        item["at"] = unixNow() + std::max<std::int64_t>(1, item["left"].asInt());
        item["left"] = 0;
    });
    add("pause", [](Store& store, const Json&) {
        auto& item = entry(store);
        const auto left = item["at"].asInt() - unixNow();
        if (left <= 0) return;
        item["at"] = 0;
        item["left"] = left;
    });
    add("skip", [](Store& store, const Json&) {
        auto& item = entry(store);
        advancePomodoro(item, unixNow(), {}, false, item["at"].asInt() > 0);
    });
    add("reset", [](Store& store, const Json&) {
        auto& item = entry(store);
        item["phase"] = "work";
        item["finished"] = 0;
        item["at"] = 0;
        item["left"] = item["length"] = item["work"].asInt(25) * 60;
    });
    add("configure", [](Store& store, const Json& input) {
        auto& item = entry(store);
        const bool untouched = item["at"].asInt() <= 0 && item["left"].asInt() == item["length"].asInt();
        for (const auto& option : options) {
            const auto value = input[option.name].asInt(item[option.name].asInt(option.value));
            if (value < 1 || value > option.high) throw web::ToolError("tools.error.input");
            item[option.name] = value;
        }
        item["auto"] = input["auto"].asBool(item["auto"].asBool(true));
        if (untouched) item["left"] = item["length"] = item[item["phase"].asString()].asInt(25) * 60;
    });
}

}
