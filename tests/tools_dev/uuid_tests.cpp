#include "test.h"
#include "web/module.h"

#include <regex>
#include <set>

namespace mt::dev { web::Module module(); }

using namespace mt;

namespace {

std::vector<std::string> make(const Json& input) {
    web::Call call;
    const auto result = dev::module().operations.at("dev.uuid.make")(input, call);
    std::vector<std::string> items;
    for (const auto& item : result["items"].asArray()) items.push_back(item.asString());
    return items;
}

bool refused(const Json& input) {
    try { make(input); } catch (const web::ToolError& error) { return error.key == "tools.error.input"; }
    return false;
}

}

MT_TEST(uuid_v4_has_the_right_form_and_does_not_repeat) {
    const auto items = make(Json::Object{{"count", 2000}});
    const std::regex form("[0-9a-f]{8}-[0-9a-f]{4}-4[0-9a-f]{3}-[89ab][0-9a-f]{3}-[0-9a-f]{12}");
    for (const auto& item : items) MT_CHECK(std::regex_match(item, form));
    MT_EQ(std::set<std::string>(items.begin(), items.end()).size(), 2000u);
}

MT_TEST(uuid_v7_is_ordered_and_can_be_upper_case) {
    const auto items = make(Json::Object{{"count", 10000}, {"version", 7}, {"upper", true}});
    const std::regex form("[0-9A-F]{8}-[0-9A-F]{4}-7[0-9A-F]{3}-[89AB][0-9A-F]{3}-[0-9A-F]{12}");
    for (const auto& item : items) MT_CHECK(std::regex_match(item, form));
    MT_CHECK(std::is_sorted(items.begin(), items.end()));
    MT_EQ(std::set<std::string>(items.begin(), items.end()).size(), 10000u);
}

MT_TEST(uuid_checks_its_input) {
    for (const auto& input : {Json(Json::Object{{"count", 0}}), Json(Json::Object{{"count", 10001}}), Json(Json::Object{{"version", 5}})}) MT_CHECK(refused(input));
    MT_EQ(make(Json::Object{}).size(), 1u);
}
