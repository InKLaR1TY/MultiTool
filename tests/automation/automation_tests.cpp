#include "automation/automation.h"
#include "shared/i18n.h"
#include "test.h"

using namespace mt;

namespace {

Json good() {
    return *parseJson(R"({"version":1,"extra":7,
        "chains":[{"id":"user.1a2b3c4d","title":"Для сайта","accepts":"files","steps":[{"action":"image.resize","params":{"size":"1280"}},{"action":"archive.create"}]},
                  {"id":"user.00000001","title":"Text","accepts":"text","steps":[{"action":"text.trim"}]}],
        "commands":[{"id":"user.5e6f7a8b","title":"Edit","accepts":"files","fileTypes":["TXT"],"program":"C:\\Tools\\edit.exe","arguments":["{files}","--name={stem}"],"together":true}],
        "triggers":[{"id":"9c0d1e2f","kind":"folder","action":"user.1a2b3c4d","folder":{"path":"D:\\In","types":["png"]}},
                    {"id":"9c0d1e30","enabled":true,"kind":"time","action":"user.5e6f7a8b","time":{"at":"18:30","days":[5,1]}},
                    {"id":"9c0d1e31","kind":"device","action":"system.info","device":{"event":"arrive","type":"disk"}}]})");
}

std::string problemOf(Json json) {
    AutomationProblem problem;
    return readAutomations(json, &problem) ? std::string{} : problem.key;
}

}

MT_TEST(a_document_is_read_with_its_defaults) {
    const auto read = readAutomations(good());
    MT_CHECK(read && read->chains.size() == 2 && read->commands.size() == 1 && read->triggers.size() == 3);
    MT_CHECK(read->commands[0].fileTypes == std::vector<std::string>{"txt"} && read->commands[0].seconds == 60 && read->commands[0].window);
    MT_CHECK(!read->triggers[0].enabled && read->triggers[1].minute == 18 * 60 + 30 && read->triggers[1].days == std::vector<int>({1, 5}));
    MT_CHECK(readAutomations(Json::Object{})->chains.empty());
}

MT_TEST(wrong_entries_are_named) {
    const auto with = [](const char* list, const char* key, Json value) {
        auto json = good();
        json[list].asArray()[0][key] = std::move(value);
        return problemOf(json);
    };
    MT_CHECK(with("chains", "id", "user.XYZ") == "automation.error.id");
    MT_CHECK(with("chains", "steps", Json::Array{}) == "automation.error.steps");
    MT_CHECK(with("chains", "steps", Json::Array{Json::Object{{"action", "user.00000001"}}}) == "automation.error.nested");
    MT_CHECK(with("chains", "accepts", "none") == "automation.error.accepts");
    MT_CHECK(with("chains", "title", "  ") == "automation.error.title");
    MT_CHECK(with("commands", "program", "edit.exe") == "automation.error.program");
    MT_CHECK(with("commands", "program", "\\\\server\\share\\edit.exe") == "automation.error.program");
    MT_CHECK(with("commands", "arguments", Json::Array{"-x{files}"}) == "automation.error.arguments");
    MT_CHECK(with("commands", "result", "replace") == "automation.error.result");
    MT_CHECK(with("commands", "id", "user.1a2b3c4d") == "automation.error.id");
    MT_CHECK(with("triggers", "kind", "network") == "automation.error.kind");
    auto json = good();
    json["triggers"].asArray()[1]["time"]["at"] = "24:00";
    MT_CHECK(problemOf(json) == "automation.error.time");
}

MT_TEST(own_actions_join_the_registry_with_their_titles) {
    ActionRegistry registry;
    std::string ran;
    registerUserActions(registry, *readAutomations(good()), {.chain = [&](const Chain& chain, const ActionContext&, const Json&) {
        ran = chain.id;
        return ActionResult{true};
    }});
    MT_CHECK(registry.all().size() == 3 && tr("action.user.1a2b3c4d") == "Для сайта");
    ActionContext context;
    context.kind = ContextKind::Files;
    context.files = {L"C:\\a.txt"};
    MT_CHECK(registry.forContext(context).size() == 2 && registry.find("user.5e6f7a8b")->batch == "all");
    MT_CHECK(registry.run("user.1a2b3c4d", context, Json::Object{}).ok && ran == "user.1a2b3c4d");
    MT_CHECK(registry.run("user.5e6f7a8b", context, Json::Object{}).errorKey == "error.action.unknown");
}

MT_TEST(new_ids_are_valid) {
    MT_CHECK(isUserAction(newUserId()) && newUserId() != newUserId() && newTriggerId().size() == 8);
    MT_CHECK(!isUserAction("user.") && !isUserAction("user.1a2b3c4dd") && !isUserAction("text.1a2b3c4d"));
}
