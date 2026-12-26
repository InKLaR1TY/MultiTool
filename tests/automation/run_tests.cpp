#include "automation/run.h"
#include "shared/paths.h"
#include "shared/strings.h"
#include "test.h"
#include "text/text.h"

#include <chrono>
#include <thread>

using namespace mt;
using namespace std::chrono_literals;

namespace {

Command probe(std::vector<std::string> arguments, ContextKind accepts = ContextKind::Files) {
    Command command;
    command.id = "user.00000001";
    command.title = "Probe";
    command.accepts = accepts;
    command.folder = executableDir().native();
    command.program = (executableDir() / L"mt_test_probe.exe").native();
    command.arguments = std::move(arguments);
    command.window = false;
    command.result = CommandResult::Copy;
    command.seconds = 20;
    return command;
}

ActionContext files(std::vector<std::wstring> names) {
    ActionContext context;
    context.kind = ContextKind::Files;
    context.files = std::move(names);
    return context;
}

ActionContext text(std::string value) {
    ActionContext context;
    context.kind = ContextKind::Text;
    context.text = std::move(value);
    return context;
}

}

MT_TEST(command_arguments_reach_the_program_unchanged) {
    auto command = probe({"args", "{file}", "--name={stem}", "{ext}", "{folder}", "{other} {", ""});
    const auto result = runCommand(command, files({L"C:\\Мои файлы\\a & b %PATH% ^ (1).tar.gz"}));
    MT_EQ(result.text, "C:\\Мои файлы\\a & b %PATH% ^ (1).tar.gz\r\n--name=a & b %PATH% ^ (1).tar\r\ngz\r\nC:\\Мои файлы\r\n{other} {");
}

MT_TEST(command_text_is_data) {
    const std::string wild = "line \"one\" \\\n--exec {file} & calc \\\"";
    MT_EQ(runCommand(probe({"args", "{text}"}, ContextKind::Text), text(wild)).text, "line \"one\" \\\r\n--exec {file} & calc \\\"");
    MT_EQ(runCommand(probe({"read"}, ContextKind::Text), text("один\nдва")).text, "один|два|");
    MT_EQ(runCommand(probe({"args"}, ContextKind::Text), text(std::string("a\0b", 3))).errorKey, "error.command.text");
}

MT_TEST(command_takes_files_together_or_one_by_one) {
    auto command = probe({"args", "{files}"});
    MT_EQ(runCommand(command, files({L"C:\\a", L"C:\\b"})).text, "C:\\a\r\nC:\\b");
    command.together = true;
    std::vector<std::wstring> many;
    for (int i = 0; i < 500; ++i) many.push_back(L"C:\\f" + std::to_wstring(i));
    MT_CHECK(runCommand(command, files(many)).text.ends_with("C:\\f499"));
    for (auto& name : many) name += std::wstring(100, L'x');
    MT_EQ(runCommand(command, files(many)).errorKey, "error.command.long");
}

MT_TEST(command_failures_are_explained) {
    const auto failed = runCommand(probe({"fail"}), files({L"C:\\a"}));
    MT_CHECK(!failed.ok && failed.errorKey == "error.command.code" && failed.errorDetail == "7: no such thing");
    auto slow = probe({"wait"});
    slow.seconds = 1;
    const auto start = std::chrono::steady_clock::now();
    MT_EQ(runCommand(slow, files({L"C:\\a"})).errorKey, "error.command.time");
    MT_CHECK(std::chrono::steady_clock::now() - start < 5s);
    MT_EQ(runCommand(probe({"flood"}), files({L"C:\\a"})).errorKey, "error.command.output");
    auto absent = probe({});
    absent.program = L"C:\\none\\none.exe";
    MT_EQ(runCommand(absent, files({L"C:\\a"})).errorKey, "error.command.missing");
}

MT_TEST(command_can_be_stopped_and_leaves_no_children) {
    std::stop_source stop;
    auto context = files({L"C:\\a"});
    context.stop = stop.get_token();
    std::jthread later([&] { std::this_thread::sleep_for(300ms); stop.request_stop(); });
    MT_CHECK(runCommand(probe({"wait"}), context).cancelled);
    const auto result = runCommand(probe({"quiet"}), files({L"C:\\a"}));
    MT_CHECK(result.ok);
    const WinHandle child(OpenProcess(SYNCHRONIZE, FALSE, static_cast<DWORD>(std::stoul(result.text))));
    MT_CHECK(!child || WaitForSingleObject(child.get(), 5000) == WAIT_OBJECT_0);
}

MT_TEST(batch_files_get_no_text_and_no_percent) {
    MT_CHECK(throughShell(L"C:\\x\\Run.BAT") && throughShell(L"C:\\Windows\\System32\\cmd.exe") && !throughShell(L"C:\\x\\run.exe"));
    auto command = probe({"{file}"});
    command.program = L"C:\\x\\run.bat";
    std::string key;
    MT_CHECK(!commandLine(command, files({L"C:\\%PATH%.txt"}), &key) && key == "error.command.percent");
    MT_CHECK(commandLine(command, files({L"C:\\a&b.txt"}), &key).has_value());
    AutomationProblem problem;
    MT_CHECK(!readAutomations(*parseJson(R"({"commands":[{"id":"user.00000001","title":"x","accepts":"text","program":"C:\\a.bat","arguments":["{text}"]}]})"), &problem));
    MT_EQ(problem.key, "automation.error.shell_text");
}

MT_TEST(text_chain_passes_the_text_on) {
    ActionRegistry registry;
    registerTextActions(registry);
    Chain chain{"user.00000002", "Tidy", ContextKind::Text, {{"text.trim", Json::Object{}}, {"text.upper", Json::Object{}}}};
    MT_CHECK(!chainProblem(chain, registry));
    const auto done = runTextChain(chain, registry, text("  привет  "));
    MT_CHECK(done.ok && done.text == "ПРИВЕТ");
    chain.steps.push_back({"text.count", Json::Object{}});
    MT_CHECK(chainProblem(chain, registry)->step == 3 && !runTextChain(chain, registry, text("a")).ok);
}
