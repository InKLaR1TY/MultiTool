#include "shared/i18n.h"
#include "shared/ipc.h"
#include "shared/job_file.h"
#include "shared/paths.h"
#include "shared/process_launch.h"
#include "test.h"
#include "tools/host/notice.h"
#include "tools/host/options.h"
#include "tools/host/protocol.h"

#include <ctime>
#include <mutex>

using namespace mt;
using namespace mt::tools;

namespace {

std::optional<Options> options(std::vector<std::wstring_view> args) { return readOptions(args); }

std::string message(std::string_view method, const Json& payload, std::int64_t id = 1) {
    return dumpJson(Json::Object{{"id", id}, {"method", method}, {"payload", payload}});
}

DWORD start(const std::vector<std::wstring>& args) {
    const auto process = launchProcess(executableDir() / L"mt-tools.exe", args);
    if (!process || WaitForSingleObject(process.get(), 10000) != WAIT_OBJECT_0) {
        if (process) TerminateProcess(process.get(), 99);
        return 99;
    }
    DWORD code = 99;
    GetExitCodeProcess(process.get(), &code);
    return code;
}

}

MT_TEST(command_line_accepts_known_tools_only) {
    const auto window = options({L"--tool", L"file.rename", L"--job", L"C:\\x.json", L"--window", L"123"});
    MT_CHECK(window && window->mode == Mode::Window);
    MT_EQ(window->tool->id, "file.rename");
    MT_CHECK(window->job == L"C:\\x.json" && window->window == reinterpret_cast<HWND>(123));
    MT_CHECK(options({L"--run", L"window.topmost"})->mode == Mode::Run);
    MT_CHECK(options({L"--alarm"})->mode == Mode::Alarm);
    MT_CHECK(options({L"--elevated", L"{00000000-0000-0000-0000-000000000001}"})->channel == L"{00000000-0000-0000-0000-000000000001}");
    for (const auto& args : std::vector<std::vector<std::wstring_view>>{{}, {L"--tool"}, {L"--tool", L"file.hash"}, {L"--tool", L"../x"},
        {L"--tool", L"file.rename", L"--job"}, {L"--tool", L"file.rename", L"--window", L"abc"}, {L"--tool", L"file.rename", L"--window", L"-1"},
        {L"--tool", L"file.rename", L"--other", L"1"}, {L"--run", L"window.topmost", L"--job", L"C:\\x.json"}, {L"--alarm", L"x"}, {L"--elevated"}, {L"--elevated", L"C:\\a.json"}, {L"--elevated", L"\\\\.\\pipe\\x"}, {L"--elevated", L"{00000000-0000-0000-0000-000000000001}", L"x"},
        {L"--tool", L"file.rename", L"--job", L"C:\\a", L"--job", L"C:\\b"}}) MT_CHECK(!options(args));
}

MT_TEST(task_is_checked) {
    const auto task = readTask(Json::Object{{"files", Json::Array{"C:\\Папка\\a.txt"}}, {"text", "текст"}, {"params", Json::Object{{"a", 1}}}});
    MT_CHECK(task && task->files.size() == 1 && task->text == "текст" && task->params["a"].asInt() == 1);
    MT_CHECK(readTask(Json::Object{}));
    for (const auto& wrong : {Json(), Json(Json::Array{}), Json(Json::Object{{"files", "x"}}), Json(Json::Object{{"files", Json::Array{""}}}),
        Json(Json::Object{{"files", Json::Array{"relative.txt"}}}), Json(Json::Object{{"files", Json::Array{5}}}), Json(Json::Object{{"text", 1}}),
        Json(Json::Object{{"params", Json::Array{}}}), Json(Json::Object{{"command", "x"}}),
        Json(Json::Object{{"files", Json::Array{std::string("C:\\a\0b", 6)}}})}) MT_CHECK(!readTask(wrong));
}

MT_TEST(job_file_is_read_once_from_the_own_folder) {
    const auto file = writeJobFile(Json::Object{{"text", "x"}});
    MT_CHECK(!file.empty() && ownJobFile(file));
    std::string error;
    const auto job = takeJobFile(file, error);
    MT_CHECK(job && (*job)["text"].asString() == "x" && error.empty());
    MT_CHECK(!std::filesystem::exists(file));
    MT_CHECK(!takeJobFile(file, error) && !error.empty());
    MT_CHECK(!ownJobFile(file.parent_path().parent_path() / file.filename()));
    MT_CHECK(!ownJobFile(file.parent_path() / L"settings.json"));
    MT_CHECK(!ownJobFile(file.filename()));
}

MT_TEST(page_reaches_only_its_own_operations) {
    MT_CHECK(allowedOperation("dev.uuid", "dev.uuid.make"));
    MT_CHECK(allowedOperation("file.sort", "file.sort.undo_2"));
    for (const auto name : {"dev.uuid", "dev.uuid.", "dev.uuidx.make", "dev.json.make", "dev.uuid.Make", "dev.uuid.a.b", "dev.uuid.a b", "", "help.alarm"})
        MT_CHECK(!allowedOperation("dev.uuid", name));
    MT_CHECK(!allowedOperation("", ".make"));
}

MT_TEST(engine_operations_are_shared_across_pages) {
    MT_CHECK(allowedOperation("dev.uuid", "media.download.engine_state"));
    MT_CHECK(allowedOperation("file.hash", "media.download.engine_fetch"));
    MT_CHECK(!allowedOperation("dev.uuid", "media.download.start"));
    MT_CHECK(!allowedOperation("", "media.download.engine_state"));
}

MT_TEST(files_are_saved_only_where_the_user_chose) {
    const std::set<std::string> chosen{"C:\\a.txt"};
    MT_CHECK(allowedSave("file.listing.save", Json::Object{{"path", "C:\\a.txt"}}, chosen));
    MT_CHECK(!allowedSave("file.listing.save", Json::Object{{"path", "C:\\b.txt"}}, chosen));
    MT_CHECK(!allowedSave("file.verify.save", Json::Object{{"path", 1}}, chosen));
    MT_CHECK(!allowedSave("file.verify.save", Json::Object{}, {}));
    MT_CHECK(allowedSave("text.snippets.save", Json::Object{}, {}));
    MT_CHECK(allowedSave("file.listing.scan", Json::Object{}, {}));
}

MT_TEST(page_messages_are_checked) {
    const auto call = decode(message("call", Json::Object{{"operation", "dev.uuid.make"}, {"input", Json::Object{}}}, 7));
    MT_CHECK(call && call->id == 7 && call->method == "call");
    MT_CHECK(decode(message("chooseSave", Json::Object{{"name", "отчёт.csv"}, {"types", Json::Array{Json::Object{{"title", "CSV"}, {"patterns", Json::Array{"*.csv"}}}}}})));
    MT_CHECK(decode(message("showFile", Json::Object{{"path", "C:\\Папка\\a.txt"}})));
    MT_CHECK(decode(message("copy", Json::Object{{"text", "a"}, {"secret", true}})));
    const std::vector<std::string> wrong{message("copy", Json::Object{{"text", "a"}, {"secret", 1}}), "", "[]", "{", message("run", Json::Object{}), message("getState", Json::Object{{"a", 1}}), message("getState", Json()),
        message("getState", Json::Object{}, 0), message("getState", Json::Object{}, -4), message("call", Json::Object{{"operation", "x"}}),
        message("call", Json::Object{{"operation", 5}, {"input", Json::Object{}}}), message("call", Json::Object{{"operation", "x"}, {"input", "x"}}),
        message("cancel", Json::Object{{"call", 0}}), message("copy", Json::Object{{"text", 1}}), message("showFile", Json::Object{{"path", "a.txt"}}),
        message("chooseSave", Json::Object{{"name", "..\\x"}}), message("chooseFiles", Json::Object{{"many", 1}}),
        message("chooseFiles", Json::Object{{"types", Json::Array{Json::Object{{"title", "x"}, {"patterns", Json::Array{"*.a;b"}}}}}}),
        message("writeState", Json::Object{{"state", Json::Array{}}}), R"({"id":1,"method":"getState","payload":{},"extra":1})"};
    for (const auto& text : wrong) MT_CHECK(!decode(text));
    MT_CHECK(!decode(std::string(maxMessage + 1, ' ')));
    MT_EQ(messageId("{\"id\":12,\"method\":").value(), 12);
    MT_CHECK(!messageId("{\"id\":-1,") && !messageId("{\"id\":12") && !messageId("x"));
}

MT_TEST(page_tells_about_unsaved_text) {
    MT_CHECK(decode(message("setUnsaved", Json::Object{{"unsaved", true}})));
    MT_CHECK(decode(message("setUnsaved", Json::Object{{"unsaved", false}, {"settled", true}})));
    MT_CHECK(!decode(message("setUnsaved", Json::Object{})));
    MT_CHECK(!decode(message("setUnsaved", Json::Object{{"unsaved", 1}})));
    MT_CHECK(!decode(message("setUnsaved", Json::Object{{"unsaved", true}, {"settled", "yes"}})));
}

MT_TEST(tool_state_has_a_size_limit) {
    MT_CHECK(readState("dev.uuid").asObject().empty());
    MT_CHECK(writeState("dev.uuid", Json::Object{{"count", 5}}));
    MT_EQ(readState("dev.uuid")["count"].asInt(), 5);
    MT_CHECK(readState("help.notes").asObject().empty());
    std::string error;
    MT_CHECK(!writeState("dev.uuid", Json::Object{{"text", std::string(maxState, 'x')}}, &error));
    MT_EQ(error, "tools.error.too_large");
    MT_EQ(readState("dev.uuid")["count"].asInt(), 5);
    std::filesystem::remove(stateFile("dev.uuid"));
}

MT_TEST(notice_shows_the_result_or_the_error) {
    MT_CHECK(noticeFor("window.topmost", {true, Json::Object{}, {}, {}}).isNull());
    const auto good = noticeFor("window.topmost", {true, Json::Object{{"message", "tools.copied"}}, {}, {}});
    MT_CHECK(!good["error"].asBool() && !good["message"].asString().empty() && good["message"].asString() != "tools.copied");
    const auto bad = noticeFor("window.topmost", {false, {}, "nowhere.key", "7"});
    MT_CHECK(bad["error"].asBool() && bad["message"].asString().find("(7)") != std::string::npos && bad["message"].asString().find("nowhere") == std::string::npos);
}

MT_TEST(an_alarm_is_done_only_after_it_was_shown) {
    std::vector<std::string> sent;
    bool ready = false, shows = false, saves = true;
    const auto core = [&](std::string_view type, const Json& payload) -> PipeReply {
        sent.emplace_back(type);
        if (type == "alarm_state") return {true, Json::Object{{"ready", ready}, {"shown", Json::Array{"old@1"}}, {"attempt", 5}}, {}};
        if (type == "notify") {
            MT_EQ(payload["alarms"], Json(Json::Array{"a@2"}));
            MT_EQ(payload["message"].asString(), "tea");
            MT_CHECK(payload["title"].asString() != "action.help.timer" && !payload["title"].asString().empty());
            return {shows, {}, shows ? "" : "core.notification_unavailable"};
        }
        return {true, Json::Object{}, {}};
    };
    std::vector<std::size_t> known;
    const auto alarm = [&](const Json& input) -> web::Outcome {
        known.push_back(input["shown"].asArray().size());
        if (known.back() > 1) return {true, Json::Object{{"saved", saves}}, {}, {}};
        return {true, Json::Object{{"saved", saves}, {"message", "help.alarm.message"}, {"value", "tea"}, {"action", "help.timer"}, {"alarms", Json::Array{"a@2"}}}, {}, {}};
    };
    MT_CHECK(deliverAlarms(alarm, core) == Delivery::Waiting);
    MT_CHECK(known.empty());
    ready = true;
    MT_CHECK(deliverAlarms(alarm, core) == Delivery::Waiting);
    MT_CHECK(known == std::vector<std::size_t>{1});
    known.clear();
    sent.clear();
    shows = true;
    MT_CHECK(deliverAlarms(alarm, core) == Delivery::Done);
    MT_CHECK((known == std::vector<std::size_t>{1, 2}));
    MT_CHECK((sent == std::vector<std::string>{"alarm_state", "notify", "alarms_changed"}));
    known.clear();
    sent.clear();
    saves = false;
    MT_CHECK(deliverAlarms(alarm, core) == Delivery::Failed);
    MT_CHECK((sent == std::vector<std::string>{"alarm_state", "notify"}));
}

MT_TEST(program_brings_an_alarm_to_the_core_of_its_own_data_folder) {
    MT_CHECK(ownDataPlace() && pipeName() != sessionPipeName());
    const auto file = dataDir() / L"alarms.json";
    MT_CHECK(writeFileAtomic(file, dumpJson(Json::Object{{"alarms", Json::Array{Json::Object{
        {"id", "t"}, {"kind", "timer"}, {"text", "tea"}, {"at", std::time(nullptr) - 1000}, {"length", 60}}}}})));
    std::mutex mutex;
    std::vector<std::string> types;
    Json notice;
    bool shows = false;
    PipeServer core;
    std::string error;
    MT_CHECK(core.start([&](std::string_view type, const Json& payload) -> PipeReply {
        const std::lock_guard lock(mutex);
        types.emplace_back(type);
        if (type == "alarm_state") return {true, Json::Object{{"ready", true}, {"shown", Json::Array{}}, {"attempt", 1}}, {}};
        if (type != "notify") return {true, Json::Object{}, {}};
        notice = payload;
        return {shows, Json::Object{}, shows ? "" : "core.notification_unavailable"};
    }, &error));
    MT_EQ(start({L"--alarm"}), 0u);
    auto root = *parseJson(*readFile(file));
    MT_EQ(root["pending"].asArray().size(), 1u);
    MT_EQ(root["alarms"].asArray()[0]["at"].asInt(), 0);
    {
        const std::lock_guard lock(mutex);
        MT_CHECK(notice["message"].asString().starts_with("tea (") && notice["title"].asString() == tr("action.help.timer"));
        shows = true;
        types.clear();
    }
    MT_EQ(start({L"--alarm"}), 0u);
    core.stop();
    root = *parseJson(*readFile(file));
    MT_CHECK(root["pending"].asArray().empty());
    MT_CHECK((types == std::vector<std::string>{"alarm_state", "notify", "alarms_changed"}));
    std::filesystem::remove(file);
}

MT_TEST(program_refuses_wrong_calls_quietly) {
    MT_EQ(start({}), 2u);
    MT_EQ(start({L"--tool", L"file.hash"}), 2u);
    MT_EQ(start({L"--alarm"}), 0u);
    MT_CHECK(start({L"--elevated", L"{00000000-0000-0000-0000-000000000001}"}) == 4u);
}
