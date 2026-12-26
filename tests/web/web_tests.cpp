#include "test.h"
#include "web/module_host.h"
#include "web/page.h"

#include <atomic>
#include <future>
#include <map>
#include <mutex>
#include <thread>

using namespace mt;
using namespace mt::web;
using namespace std::chrono_literals;

namespace {

std::filesystem::path sampleFile() { return std::filesystem::path(MT_SAMPLE_FOLDER L"mt_test_web_sample.dll").make_preferred(); }

const ModuleLibrary& sample() {
    static const auto library = ModuleLibrary::load(sampleFile());
    if (!library) throw std::runtime_error("sample module");
    return *library;
}

Outcome call(std::string_view name, const Json& input = Json::Object{}, std::stop_token stop = {}, const std::function<void(Json)>& progress = [](Json) {}) {
    return sample().call(name, input, {}, std::move(stop), progress);
}

}

MT_TEST(only_the_own_page_is_allowed) {
    MT_CHECK(allowedPage(L"https://multitool.local/index.html"));
    for (const auto uri : {L"http://multitool.local/index.html", L"https://multitool.local/", L"https://multitool.local/index.html?x",
        L"https://multitool.local.example.org/index.html", L"file:///C:/index.html", L"about:blank", L""}) {
        MT_CHECK(!allowedPage(uri));
    }
}

MT_TEST(module_returns_unicode_and_large_answers) {
    const Json input = Json::Object{{"текст", "Привет, \xF0\x9F\x8C\x8D"}, {"empty", Json()}, {"list", Json::Array{1, 2.5, true}}};
    const auto small = call("sample.echo", input);
    MT_CHECK(small.ok);
    MT_EQ(dumpJson(small.data), dumpJson(input));
    const Json large = Json::Object{{"text", std::string(20 * 1024 * 1024, 'x')}};
    const auto big = call("sample.echo", large);
    MT_CHECK(big.ok);
    MT_EQ(big.data["text"].asString().size(), large["text"].asString().size());
}

MT_TEST(module_errors_arrive_as_keys) {
    const auto refused = call("sample.refuse");
    MT_CHECK(!refused.ok);
    MT_EQ(refused.key, "sample.error");
    MT_EQ(refused.detail, "подробность");
    const auto crashed = call("sample.crash");
    MT_EQ(crashed.key, "tools.error.failed");
    MT_EQ(crashed.detail, "boom");
    MT_EQ(call("sample.odd").key, "tools.error.failed");
    MT_EQ(call("sample.missing").key, "tools.error.unknown");
    MT_CHECK(sample().has("sample.echo") && !sample().has("sample.missing") && !sample().has("sample.ech"));
}

MT_TEST(module_receives_both_windows) {
    const auto outcome = sample().call("sample.windows", Json::Object{}, {reinterpret_cast<HWND>(11), reinterpret_cast<HWND>(22)}, {}, [](Json) {});
    MT_EQ(outcome.data["owner"].asInt(), 11);
    MT_EQ(outcome.data["target"].asInt(), 22);
}

MT_TEST(module_reports_progress_in_order) {
    std::vector<std::int64_t> seen;
    const auto outcome = call("sample.steps", Json::Object{{"count", 500}}, {}, [&](Json data) { seen.push_back(data["done"].asInt()); });
    MT_CHECK(outcome.ok);
    MT_EQ(seen.size(), 500u);
    for (std::size_t i = 0; i < seen.size(); ++i) MT_EQ(seen[i], static_cast<std::int64_t>(i + 1));
}

MT_TEST(module_stops_when_asked) {
    std::stop_source before;
    before.request_stop();
    MT_EQ(call("sample.wait", Json::Object{}, before.get_token()).key, "tools.error.cancelled");
    std::stop_source later;
    const auto outcome = call("sample.wait", Json::Object{}, later.get_token(), [&](Json) { later.request_stop(); });
    MT_EQ(outcome.key, "tools.error.cancelled");
}

MT_TEST(unsuitable_libraries_are_refused) {
    std::string error;
    MT_CHECK(!ModuleLibrary::load(L"mt_test_web_sample.dll", &error) && error == "path");
    MT_CHECK(!ModuleLibrary::load(sampleFile().parent_path() / L"missing.dll", &error) && error == "126");
    MT_CHECK(!ModuleLibrary::load(sampleFile().parent_path() / L"mt_test_web_stranger.dll", &error) && error == "version");
}

MT_TEST(host_runs_calls_side_by_side_and_cancels_one) {
    std::mutex mutex;
    std::map<std::int64_t, Outcome> done;
    std::promise<void> started;
    ModuleHost host(sampleFile(), [&](std::int64_t id, Json) { if (id == 1) started.set_value(); },
        [&](std::int64_t id, Outcome outcome) {
            const std::lock_guard lock(mutex);
            done.emplace(id, std::move(outcome));
        });
    MT_CHECK(host.start(1, "sample.wait", Json::Object{}, {}));
    MT_CHECK(started.get_future().wait_for(10s) == std::future_status::ready);
    MT_CHECK(!host.start(1, "sample.echo", Json::Object{}, {}));
    MT_CHECK(host.start(2, "sample.echo", Json::Object{{"a", 1}}, {}));
    for (int i = 0; i < 1000; ++i) {
        { const std::lock_guard lock(mutex); if (done.contains(2)) break; }
        std::this_thread::sleep_for(5ms);
    }
    { const std::lock_guard lock(mutex); MT_CHECK(done.contains(2) && done.at(2).ok && !done.contains(1)); }
    MT_CHECK(!host.wait(20ms));
    host.cancel(1);
    MT_CHECK(host.wait(10s));
    const std::lock_guard lock(mutex);
    MT_EQ(done.at(1).key, "tools.error.cancelled");
}

MT_TEST(host_limits_calls_and_stops_them_all) {
    std::atomic<int> finished = 0;
    ModuleHost host(sampleFile(), [](std::int64_t, Json) {}, [&](std::int64_t, Outcome) { ++finished; });
    for (std::size_t id = 1; id <= maxCalls; ++id) MT_CHECK(host.start(static_cast<std::int64_t>(id), "sample.wait", Json::Object{}, {}));
    MT_CHECK(!host.start(100, "sample.echo", Json::Object{}, {}));
    host.cancelAll();
    MT_CHECK(host.wait(10s));
    MT_EQ(finished.load(), static_cast<int>(maxCalls));
}

MT_TEST(host_forgets_the_calls_of_a_lost_page) {
    std::mutex mutex;
    std::vector<std::pair<std::int64_t, Outcome>> done;
    std::promise<void> started;
    ModuleHost host(sampleFile(), [&](std::int64_t, Json) { started.set_value(); }, [&](std::int64_t id, Outcome outcome) {
        const std::lock_guard lock(mutex);
        done.emplace_back(id, std::move(outcome));
    });
    MT_CHECK(host.start(1, "sample.wait", Json::Object{}, {}));
    MT_CHECK(started.get_future().wait_for(10s) == std::future_status::ready);
    host.forget();
    MT_CHECK(host.start(1, "sample.echo", Json::Object{{"a", 1}}, {}));
    MT_CHECK(host.wait(10s));
    for (int i = 0; i < 1000; ++i) {
        { const std::lock_guard lock(mutex); if (!done.empty()) break; }
        std::this_thread::sleep_for(5ms);
    }
    const std::lock_guard lock(mutex);
    MT_EQ(done.size(), 1u);
    MT_CHECK(done.front().first == 1 && done.front().second.ok);
}

MT_TEST(missing_library_is_reported_to_the_caller) {
    std::promise<Outcome> answer;
    ModuleHost host(sampleFile().parent_path() / L"missing.dll", [](std::int64_t, Json) {}, [&](std::int64_t, Outcome outcome) { answer.set_value(std::move(outcome)); });
    MT_CHECK(host.start(1, "sample.echo", Json::Object{}, {}));
    MT_EQ(answer.get_future().get().key, "tools.error.module");
    MT_CHECK(host.wait(10s));
}
