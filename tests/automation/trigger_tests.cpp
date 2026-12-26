#include "automation/automation.h"
#include "test.h"

using namespace mt;

MT_TEST(trigger_action_list_excludes_system_and_destructive_actions) {
    for (const auto* id : {"user.12345678", "file.convert", "archive.create", "archive.extract", "pdf.merge",
        "image.resize", "video.trim", "audio.trim", "media.transcribe", "auto.notice"}) MT_CHECK(allowedForTrigger(id));
    for (const auto* id : {"file.lockers", "file.encrypt", "file.clean_temp", "system.awake", "app.quit", "pdf.unknown",
        "archive.lock", "user.other", "media.download"}) MT_CHECK(!allowedForTrigger(id));
}

MT_TEST(trigger_command_approval_is_bound_to_definition) {
    Command command;
    command.program = L"C:\\Tools\\My editor.exe";
    command.arguments = {"--name={stem}", "space and \"quotes\""};
    const auto hash = commandHash(command);
    MT_CHECK(hash.size() == 64 && commandHash(command) == hash);
    MT_CHECK(triggerCommandLine(command).starts_with("\"C:\\Tools\\My editor.exe\""));
    command.arguments.push_back("{file}");
    MT_CHECK(commandHash(command) != hash);
    Json data = *parseJson(R"({"triggers":[{"id":"12345678","kind":"folder","action":"user.12345678","folder":{"path":"C:\\Inbox"}}]})");
    data["triggers"].asArray()[0]["commandHash"] = hash;
    MT_CHECK(readAutomations(data)->triggers.front().commandHash == hash);
    data["triggers"].asArray()[0]["commandHash"] = "123";
    MT_CHECK(!readAutomations(data));
}

MT_TEST(trigger_parameter_preflight_requires_an_explicit_target_and_rejects_secrets) {
    ActionInfo conversion{.id = "file.convert"};
    MT_CHECK(!triggerHasParams(conversion, Json::Object{}));
    MT_CHECK(triggerHasParams(conversion, Json::Object{{"to", "png"}}));
    ActionInfo action{.params = {{.id = "first", .type = "string", .required = true},
        {.id = "secret", .type = "string", .secret = true}}};
    MT_CHECK(!triggerHasParams(action, Json::Object{{"first", ""}}));
    MT_CHECK(triggerHasParams(action, Json::Object{{"first", "ok"}}));
    MT_CHECK(!triggerHasParams(action, Json::Object{{"first", "ok"}, {"secret", "test"}}));
}
