#include "test.h"
#include "cli/cli.h"
#include "shared/paths.h"
#include "shared/process_launch.h"
#include "shared/strings.h"

#include <objbase.h>

#include <chrono>
#include <sstream>

using namespace mt;
using namespace std::chrono_literals;

namespace {

struct Cli {
    ActionRegistry actions;
    std::ostringstream out;
    std::ostringstream errors;
    std::filesystem::path data;
    StartProcess start = [](auto, const auto&, auto&) { return false; };
    CoreRequest request = [](auto) { return PipeReply{}; };

    int run(std::initializer_list<std::wstring_view> args, std::string text = {}) {
        std::istringstream input(text);
        out.str({});
        errors.str({});
        return runCli(args, actions, data, start, request, input, out, errors);
    }
};

struct JobDirectory {
    std::filesystem::path path;
    std::filesystem::path job;

    JobDirectory() {
        GUID guid{};
        wchar_t name[39]{};
        MT_EQ(CoCreateGuid(&guid), S_OK);
        MT_CHECK(StringFromGUID2(guid, name, static_cast<int>(std::size(name))));
        path = std::filesystem::absolute(std::filesystem::path(L"cli-") += name);
    }

    ~JobDirectory() {
        std::error_code error;
        if (!job.empty()) std::filesystem::remove(job, error);
        std::filesystem::remove(path / L"jobs", error);
        std::filesystem::remove(path, error);
    }
};

}

MT_TEST(text_list_arguments_stdin_and_json) {
    Cli cli;
    ActionInfo info;
    info.id = "text.example";
    info.accepts = ContextKind::Text;
    info.params.push_back({"width", "int", 3, {}});
    info.params.push_back({"label", "string", "default", {}});
    cli.actions.add(info, [](const ActionContext& context, const Json& params) {
        return ActionResult{true, context.text + "|" + std::to_string(params["width"].asInt()) +
            "|" + params["label"].asString(), {}, {}};
    });
    MT_EQ(cli.run({L"list"}), 0);
    MT_EQ(cli.out.str(), "text.example\nfile.convert\n");
    MT_EQ(cli.run({L"run", L"text.example", L"--text", L"Текст с пробелами", L"--param", L"width=7",
        L"--param", L"label=007=x", L"--json"}), 0);
    const auto result = parseJson(cli.out.str());
    MT_CHECK(result && (*result)["ok"].asBool());
    MT_EQ((*result)["text"].asString(), "Текст с пробелами|7|007=x");
    MT_EQ(cli.run({L"run", L"text.example", L"--stdin"}, "Текст\r\n"), 0);
    MT_EQ(cli.out.str(), "Текст\r\n|3|default\n");
    MT_EQ(cli.run({L"run", L"text.example", L"--stdin"}, "\xef\xbb\xbfТекст"), 0);
    MT_EQ(cli.out.str(), "Текст|3|default\n");
    MT_EQ(cli.run({L"run", L"text.example", L"--stdin"}, "\xef\xbb\xbf"), 0);
    MT_EQ(cli.out.str(), "|3|default\n");
    MT_EQ(cli.run({L"run", L"text.example", L"--stdin"}), 0);
    MT_EQ(cli.run({L"run", L"text.example", L"--stdin", L"--json"}, "\xff"), 1);
    MT_EQ((*parseJson(cli.out.str()))["errorKey"].asString(), "cli.error.stdin");
}

MT_TEST(help_and_version_succeed_on_standard_output) {
    Cli cli;
    MT_EQ(cli.run({L"--help"}), 0);
    MT_CHECK(cli.out.str().find("mt convert") != std::string::npos);
    MT_CHECK(cli.errors.str().empty());
    MT_EQ(cli.run({L"--version"}), 0);
    MT_CHECK(cli.out.str().starts_with("MultiTool "));
    MT_CHECK(cli.errors.str().empty());
    MT_EQ(cli.run({L"--help", L"extra"}), 2);
    MT_CHECK(cli.out.str().empty());
}

MT_TEST(usage_and_action_failure_are_distinct) {
    Cli cli;
    MT_EQ(cli.run({}), 2);
    MT_EQ(cli.run({L"run"}), 2);
    MT_EQ(cli.run({L"run", L"x", L"--stdin", L"--text", L"y"}), 2);
    MT_EQ(cli.run({L"run", L"x", L"--text", L"y", L"file"}), 2);
    MT_EQ(cli.run({L"run", L"x", L"--param", L"a"}), 2);
    MT_EQ(cli.run({L"run", L"x", L"--param", L"a=b", L"--param", L"a=c"}), 2);
    MT_EQ(cli.run({L"run", L"x", L"--typo"}), 2);
    MT_EQ(cli.run({L"status", L"extra"}), 2);
    MT_EQ(cli.run({L"convert", L"x"}), 2);
    MT_EQ(cli.run({L"convert", L"--to", L"png"}), 2);
    MT_EQ(cli.run({L"run", L"x", L"--json"}), 1);
    MT_EQ((*parseJson(cli.out.str()))["errorKey"].asString(), "error.action.unknown");
    ActionInfo files;
    files.id = "file.example";
    files.accepts = ContextKind::Files;
    cli.actions.add(files, [](const ActionContext& context, const Json&) {
        MT_EQ(context.files, std::vector<std::wstring>{L"--имя.png"});
        return ActionResult{true, "ok", {}, {}};
    });
    MT_EQ(cli.run({L"run", L"file.example", L"--", L"--имя.png"}), 0);
}

MT_TEST(conversion_alias_and_run_enqueue_a_single_job) {
    JobDirectory job;
    std::filesystem::create_directories(job.path);
    const auto first = job.path / L"фото 1.jpg", second = job.path / L"фото 2.jpg";
    MT_CHECK(writeFileAtomic(first, "1") && writeFileAtomic(second, "2"));
    int exitCode = 0;
    Cli cli;
    cli.data = job.path;
    int launches = 0;
    cli.start = [&](std::wstring_view process, const auto& args, auto&) {
        ++launches;
        MT_EQ(process, L"mt-worker.exe");
        MT_EQ(args.size(), 2u);
        MT_EQ(args.front(), L"--job");
        job.job = args.back();
        const auto document = readFile(job.job);
        MT_CHECK(document);
        const auto json = parseJson(*document);
        MT_CHECK(json);
        MT_EQ((*json)["action"].asString(), "file.convert");
        MT_EQ((*json)["params"]["to"].asString(), "png");
        MT_EQ((*json)["files"].asArray().size(), 2u);
        MT_CHECK((*json)["files"].asArray()[0].asString().ends_with("фото 1.jpg"));
        MT_CHECK(std::filesystem::path(args.back()).is_absolute());
        MT_CHECK(std::filesystem::remove(job.job));
        const auto pipe = utf8ToWide((*json)["report"].asString()).value();
        MT_CHECK(pipeRequest("ping", Json::Object{{"process", static_cast<int>(GetCurrentProcessId())}}, pipeTimeout, pipe).ok);
        MT_CHECK(pipeRequest("notify", Json::Object{{"exitCode", exitCode}, {"bodyKey", "worker.notify_failed"}}, pipeTimeout, pipe).ok);
        return true;
    };
    MT_EQ(cli.run({L"convert", first.native(), second.native(), L"--to", L"png"}), 0);
    MT_EQ(cli.run({L"run", L"file.convert", first.native(), second.native(), L"--param", L"to=png", L"--json"}), 0);
    MT_EQ(launches, 2);
    MT_CHECK((*parseJson(cli.out.str()))["ok"].asBool());
    exitCode = 1;
    MT_EQ(cli.run({L"convert", first.native(), second.native(), L"--to", L"png"}), 1);
    MT_CHECK(!cli.errors.str().empty());
    cli.start = [&](auto, const auto& args, auto& error) {
        job.job = args.back();
        error = "failed";
        return false;
    };
    MT_EQ(cli.run({L"convert", first.native(), L"--to", L"png"}), 1);
    MT_CHECK(!std::filesystem::exists(job.job));
    launches = 0;
    cli.start = [&](auto, const auto&, auto&) { ++launches; return false; };
    MT_EQ(cli.run({L"convert", (job.path / L"нет.jpg").native(), L"--to", L"png"}), 1);
    MT_EQ(cli.run({L"convert", first.native(), L"--to", L"nonsense"}), 1);
    MT_EQ(cli.run({L"run", L"file.convert", first.native(), L"--param", L"to=rar", L"--json"}), 1);
    MT_EQ((*parseJson(cli.out.str()))["errorKey"].asString(), "error.convert.target");
    MT_EQ(launches, 0);
    std::filesystem::remove(first);
    std::filesystem::remove(second);
}

MT_TEST(convert_waits_for_the_worker_and_passes_its_result) {
    JobDirectory job;
    std::filesystem::create_directories(job.path);
    const auto good = job.path / L"точка.bmp";
    const auto output = job.path / L"точка.png";
    std::string bitmap("BM\x3a\0\0\0\0\0\0\0\x36\0\0\0\x28\0\0\0\x01\0\0\0\x01\0\0\0\x01\0\x18\0\0\0\0\0\x04", 35);
    bitmap.resize(58, '\0');
    MT_CHECK(writeFileAtomic(good, bitmap));
    Cli cli;
    cli.data = job.path;
    WinHandle worker;
    cli.start = [&](std::wstring_view executable, const auto& args, auto& error) {
        worker = launchProcess(executableDir() / executable, args, &error);
        return static_cast<bool>(worker);
    };
    MT_EQ(cli.run({L"convert", good.native(), L"--to", L"png"}), 0);
    MT_CHECK(std::filesystem::exists(output));
    MT_EQ(WaitForSingleObject(worker.get(), 8000), WAIT_OBJECT_0);

    cli.start = [&](std::wstring_view, const auto& args, auto&) {
        const auto json = parseJson(*readFile(args.back()));
        std::filesystem::remove(args.back());
        const auto pipe = utf8ToWide((*json)["report"].asString()).value();
        auto dead = launchProcess(executableDir() / L"mt-worker.exe", {L"--bad"});
        MT_EQ(WaitForSingleObject(dead.get(), 5000), WAIT_OBJECT_0);
        MT_CHECK(pipeRequest("ping", Json::Object{{"process", static_cast<int>(GetProcessId(dead.get()))}}, pipeTimeout, pipe).ok);
        worker = std::move(dead);
        return true;
    };
    MT_EQ(cli.run({L"convert", good.native(), L"--to", L"png"}), 1);
    std::filesystem::remove(good);
    std::filesystem::remove(output);
}

MT_TEST(palette_receives_all_paths_once_without_a_long_command_line) {
    JobDirectory job;
    ActionContext context;
    context.kind = ContextKind::Files;
    context.files.resize(500, L"папка с пробелом\\файл.png");
    int launches = 0;
    MT_CHECK(openFileMenu(context, L"radial", {-42, 27}, nullptr, job.path,
        [&](std::wstring_view process, const auto& args, auto&) {
            ++launches;
            MT_EQ(process, L"mt-palette.exe");
            MT_EQ(args.size(), 12u);
            MT_EQ(args[1], L"radial");
            MT_EQ(args[3], L"click");
            MT_EQ(args[5], L"-42");
            MT_EQ(args[7], L"27");
            MT_EQ(args[10], L"--files-from");
            job.job = args.back();
            const auto content = readFile(job.job);
            MT_CHECK(content);
            const auto json = parseJson(*content);
            MT_CHECK(json && json->isArray());
            MT_EQ(json->asArray().size(), 500u);
            MT_CHECK(json->asArray().back().asString().ends_with("папка с пробелом\\файл.png"));
            return true;
        }).ok);
    MT_EQ(launches, 1);
}

MT_TEST(core_commands_use_pipe_and_start_at_most_once) {
    Cli cli;
    const auto pipe = L"\\\\.\\pipe\\MultiTool.MT8." + std::to_wstring(GetCurrentProcessId());
    PipeServer server;
    int starts = 0;
    cli.start = [&](std::wstring_view process, const auto& args, auto& error) {
        ++starts;
        MT_EQ(process, L"mt-core.exe");
        MT_CHECK(args.empty());
        return server.start([](std::string_view type, const Json& payload) {
            if (payload != Json::Object{}) return PipeReply{false, {}, "invalid_payload"};
            return PipeReply{true, Json::Object{{"command", type}}, {}};
        }, &error, pipe);
    };
    cli.request = [&](auto type) { return requestCore(type, cli.start, pipe); };
    MT_EQ(cli.run({L"quit"}), 1);
    MT_EQ(starts, 0);
    MT_EQ(cli.run({L"settings"}), 0);
    MT_EQ(cli.run({L"status"}), 0);
    MT_EQ((*parseJson(cli.out.str()))["command"].asString(), "status");
    MT_EQ(cli.run({L"quit"}), 0);
    MT_EQ(starts, 1);
}

MT_TEST(core_start_timeout_is_bounded) {
    const auto pipe = L"\\\\.\\pipe\\MultiTool.MT8.Timeout." + std::to_wstring(GetCurrentProcessId());
    int starts = 0;
    const auto before = std::chrono::steady_clock::now();
    const auto reply = requestCore("status", [&](auto, const auto&, auto&) { ++starts; return true; }, pipe);
    const auto elapsed = std::chrono::steady_clock::now() - before;
    MT_EQ(starts, 1);
    MT_CHECK(!reply.ok);
    MT_CHECK(reply.error == "cli.error.core_timeout" || reply.error == "pipe.timeout");
    MT_CHECK(elapsed >= 2900ms && elapsed < 3500ms);
}
