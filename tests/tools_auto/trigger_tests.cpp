#include "automation/automation.h"
#include "shared/paths.h"
#include "shared/strings.h"
#include "test.h"
#include "web/module.h"

namespace mt::automation { web::Module module(); }

using namespace mt;

namespace {

struct Page {
    web::Module module = automation::module();
    web::Call call;

    Json operator()(std::string_view name, const Json& input = {}) { return module.operations.at(std::string(name))(input, call); }
    std::string refusal(std::string_view name, const Json& input) {
        try { (*this)(name, input); }
        catch (const web::ToolError& problem) { return problem.key; }
        return {};
    }
};

Json parsed(std::string_view text) { return *parseJson(text); }

Json changed(Json item, std::string_view key, Json value) {
    item[key] = std::move(value);
    return item;
}

}

MT_TEST(trigger_page_saves_removes_and_restores) {
    Page page;
    const auto folder = wideToUtf8((dataDir() / L"in").native()).value_or("");
    const Json draft = Json::Object{{"title", "In"}, {"enabled", true}, {"kind", "folder"}, {"action", "auto.notice"},
        {"folder", Json::Object{{"path", folder}}}, {"params", Json::Object{{"message", "test"}}}};
    const auto saved = page("auto.triggers.save", Json::Object{{"item", draft}});
    MT_CHECK(saved["id"].asString().size() == 8 && loadAutomations().triggers.front().enabled);
    page("auto.triggers.save", Json::Object{{"item", changed(saved, "enabled", false)}, {"change", true}});
    MT_CHECK(!loadAutomations().triggers.front().enabled);
    const auto removed = page("auto.triggers.remove", Json::Object{{"id", saved["id"]}});
    MT_CHECK(loadAutomations().triggers.empty());
    MT_EQ(page.refusal("auto.triggers.save", Json::Object{{"item", saved}, {"change", true}}), "automation.error.gone");
    page("auto.triggers.restore", Json::Object{{"item", removed["item"]}, {"index", removed["index"]}});
    MT_EQ(loadAutomations().triggers.front().id, saved["id"].asString());
    page("auto.triggers.remove", Json::Object{{"id", saved["id"]}});
}

MT_TEST(trigger_page_refuses_unsuitable_actions) {
    Page page;
    const auto refuse = [&](std::string_view text) { return page.refusal("auto.triggers.save", Json::Object{{"item", parsed(text)}}); };
    MT_EQ(refuse(R"({"title":"a","kind":"time","action":"image.compress","time":{"at":"18:00","days":[1]}})"), "auto.triggers.event");
    MT_EQ(refuse(R"({"title":"a","kind":"time","action":"system.shutdown","time":{"at":"18:00","days":[1]}})"), "auto.triggers.action");
    MT_EQ(refuse(R"({"title":"a","kind":"time","action":"auto.notice","time":{"at":"18:00","days":[1]}})"), "auto.triggers.params");
    MT_EQ(refuse(R"({"title":"a","kind":"folder","action":"file.convert","folder":{"path":"C:\\In"}})"), "auto.triggers.params");
    MT_EQ(refuse(R"({"title":"a","kind":"time","action":"auto.notice","time":{"at":"18:00","days":[]}})"), "automation.error.days");
}

MT_TEST(trigger_page_requires_current_command_approval) {
    Page page;
    const auto command = page("auto.commands.save", Json::Object{{"item",
        parsed(R"({"title":"Example","accepts":"none","program":"C:\\Tools\\example.exe","arguments":["--one"]})")}});
    const auto known = [&] {
        const auto reply = page("auto.triggers.actions");
        for (const auto& action : reply["actions"].asArray()) if (action["id"] == command["id"]) return action;
        return Json{};
    };
    MT_EQ(known()["title"].asString(), "Example");
    MT_CHECK(known()["line"].asString().find("--one") != std::string::npos);
    const Json draft = Json::Object{{"title", "Evening"}, {"kind", "time"}, {"action", command["id"]},
        {"time", Json::Object{{"at", "18:00"}, {"days", Json::Array{1}}}}};
    auto saved = page("auto.triggers.save", Json::Object{{"item", draft}});
    saved["enabled"] = true;
    MT_EQ(page.refusal("auto.triggers.save", Json::Object{{"item", saved}, {"change", true}}), "auto.triggers.command_changed");
    saved["commandHash"] = known()["hash"];
    page("auto.triggers.save", Json::Object{{"item", saved}, {"change", true}});
    MT_CHECK(loadAutomations().triggers.front().enabled);
    page("auto.commands.save", Json::Object{{"item", changed(command, "arguments", Json::Array{"--two"})}, {"change", true}});
    MT_EQ(page.refusal("auto.triggers.save", Json::Object{{"item", saved}, {"change", true}}), "auto.triggers.command_changed");
    const auto removed = page("auto.commands.remove", Json::Object{{"id", command["id"]}});
    MT_CHECK(removed["triggers"] == Json(Json::Array{"Evening"}));
    page("auto.triggers.remove", Json::Object{{"id", saved["id"]}});
}

MT_TEST(chain_page_saves_exports_and_imports) {
    Page page;
    const auto draft = parsed(R"({"title":"Small","accepts":"files","steps":[{"action":"image.resize","params":{"size":"1280"}},{"action":"file.convert","params":{"to":"webp"}}]})");
    const auto saved = page("auto.chains.save", Json::Object{{"item", draft}});
    MT_CHECK(saved["id"].asString().starts_with("user."));
    MT_EQ(page("auto.chains.list")["items"].asArray().size(), 1U);
    const auto file = dataDir() / L"Цепочка.json";
    const auto path = wideToUtf8(file.native()).value_or("");
    page("auto.chains.export", Json::Object{{"item", saved}, {"path", path}});
    const auto read = page("auto.chains.import", Json::Object{{"path", path}});
    MT_CHECK(read["id"].isNull() && read["steps"] == draft["steps"]);
    MT_EQ(page.refusal("auto.commands.import", Json::Object{{"path", path}}), "automation.error.file_command");
    MT_CHECK(writeFileAtomic(file, "{}"));
    MT_EQ(page.refusal("auto.chains.import", Json::Object{{"path", path}}), "automation.error.file");
    const auto bad = parsed(R"({"title":"Bad","accepts":"files","steps":[{"action":"user.12345678","params":{}}]})");
    MT_CHECK(!page.refusal("auto.chains.save", Json::Object{{"item", bad}}).empty());
    page("auto.chains.remove", Json::Object{{"id", saved["id"]}});
    DeleteFileW(file.c_str());
}

MT_TEST(text_chain_can_be_tried_without_saving) {
    Page page;
    const auto chain = parsed(R"({"title":"T","accepts":"text","steps":[{"action":"text.trim","params":{}},{"action":"text.upper","params":{}}]})");
    MT_EQ(page("auto.chains.try", Json::Object{{"item", chain}, {"text", "  привет "}})["text"].asString(), "ПРИВЕТ");
    MT_CHECK(page("auto.chains.list")["items"].asArray().empty());
}
