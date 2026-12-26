#include "core/alarms.h"
#include "test.h"

using namespace mt;
using namespace mt::core;

namespace {

using Step = AlarmPlan::Step;

Json root(std::string_view text) { return *parseJson(text); }

}

MT_TEST(the_nearest_alarm_is_chosen) {
    AlarmPlan plan;
    plan.read(root(R"({"zone":"z","alarms":[{"at":500},{"at":200},{"at":"100"},{"at":0},{}]})"), "z");
    MT_EQ(plan.next(), 200);
    MT_CHECK(plan.step(199, 0) == Step::Wait && plan.step(200, 0) == Step::Run);
    MT_EQ(plan.delay(190, 0), 10'000u);
    plan.read(root(R"({"zone":"z","alarms":[{"at":500}],"pending":[{"key":"a@5","at":5}]})"), "z");
    MT_EQ(plan.next(), 5);
    plan.read(Json::Object{{"alarms", "text"}}, "z");
    MT_CHECK(!plan.next() && !plan.delay(1000, 0) && plan.step(1000, 0) == Step::Wait);
}

MT_TEST(a_timer_delay_is_never_negative_or_too_long) {
    MT_CHECK(timerDelay(100, 100) == 10);
    MT_CHECK(timerDelay(1, INT64_MAX) == 10);
    MT_CHECK(timerDelay(130, 100) == 30'000);
    MT_CHECK(timerDelay(INT64_MAX, 1) == longestTimerSeconds * 1000);
}

MT_TEST(an_alarm_that_was_not_shown_is_tried_again) {
    const auto file = root(R"({"zone":"z","alarms":[{"id":"a","at":100},{"id":"b","at":130}]})");
    AlarmPlan plan;
    plan.read(file, "z");
    plan.launched(100, 1000);
    MT_CHECK(plan.step(101, 2000) == Step::Wait);
    MT_EQ(plan.delay(101, 2000), 59'000u);
    MT_CHECK(plan.step(160, 61'000) == Step::Run);
    plan.launched(160, 61'000);
    MT_EQ(plan.delay(160, 61'000), 120'000u);
    for (int i = 0; i < 10; ++i) plan.launched(160, 61'000);
    MT_EQ(plan.delay(160, 61'000), 300'000u);
    plan.reset();
    MT_CHECK(plan.step(160, 61'000) == Step::Run);
}

MT_TEST(a_shown_alarm_that_could_not_be_saved_is_not_shown_again) {
    const auto file = root(R"({"zone":"z","alarms":[{"id":"a","at":100},{"id":"b","at":130}]})");
    AlarmPlan plan;
    plan.read(file, "z");
    plan.launched(100, 0);
    MT_CHECK(!plan.allShown(Json::Array{"a@100"}));
    plan.addShown(Json::Array{"a@100"});
    MT_CHECK(plan.allShown(Json::Array{"a@100"}) && !plan.allShown(Json::Array{"a@100", "b@130"}) && !plan.allShown(Json::Array{}));
    plan.read(file, "z");
    MT_EQ(plan.next(), 130);
    MT_EQ(plan.delay(101, 1000), 29'000u);
    MT_CHECK(plan.step(130, 30'000) == Step::Run);
    plan.addShown(Json::Array{"b@130"});
    plan.read(file, "z");
    std::uint64_t tick = 100'000;
    for (int i = 0; i < 10; ++i) plan.launched(200, tick);
    MT_EQ(plan.delay(200, tick), 3'600'000u);
    MT_EQ(plan.shown().size(), 2u);
    plan.read(root(R"({"zone":"z","alarms":[{"id":"a","at":86500}]})"), "z");
    MT_EQ(plan.shown().size(), 0u);
    MT_EQ(plan.next(), 86500);
}

MT_TEST(another_time_zone_or_clock_is_noticed) {
    const auto file = root(R"({"zone":"Moscow","alarms":[{"id":"a","at":1000}]})");
    AlarmPlan plan;
    plan.read(file, "Moscow");
    MT_CHECK(plan.step(1, 0) == Step::Wait);
    plan.clockMoved();
    MT_CHECK(plan.step(1, 0) == Step::Run);
    plan.launched(1, 0);
    MT_CHECK(plan.step(1, 1000) == Step::Wait);
    plan.read(file, "Berlin");
    plan.reset();
    MT_CHECK(plan.step(1, 0) == Step::Run);
    plan.read(root(R"({"alarms":[]})"), "Berlin");
    plan.clockMoved();
    MT_CHECK(plan.step(1, 0) == Step::Wait);
}

MT_TEST(an_unread_file_is_read_again_and_a_damaged_one_is_handled) {
    AlarmPlan plan;
    MT_CHECK(plan.unreadable() && !plan.unreadable());
    MT_CHECK(plan.step(1, 0) == Step::Read);
    MT_EQ(plan.delay(1, 0), 60'000u);
    plan.damaged();
    MT_CHECK(plan.step(1, 0) == Step::Run);
    plan.launched(1, 0);
    MT_CHECK(plan.step(2, 1000) == Step::Wait);
    plan.clear();
    MT_CHECK(!plan.delay(1, 0));
}
