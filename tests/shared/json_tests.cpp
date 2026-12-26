#include "json.h"
#include "test.h"

#include <limits>

using mt::Json;
using mt::dumpJson;
using mt::parseJson;

MT_TEST(json_round_trip_and_order) {
    const auto parsed = parseJson(R"({"z":[null,true,false,1,-3,4.25,1e2,"Привет"],"a":{}})");
    MT_CHECK(parsed);
    MT_EQ(parsed->asObject().front().first, "z");
    MT_EQ(parsed->asObject().back().first, "a");
    MT_EQ(parseJson(dumpJson(*parsed)), parsed);
    MT_EQ(parseJson(dumpJson(*parsed, 2)), parsed);
    MT_CHECK(dumpJson(*parsed, 2).starts_with("{\n  \"z\": ["));
}

MT_TEST(json_string_escapes) {
    const auto parsed = parseJson(R"("\"\\\/\b\f\n\r\t\u0000\u001f\u0416")");
    MT_CHECK(parsed);
    const auto expected = std::string("\"\\/\b\f\n\r\t", 8) + '\0' + '\x1f' + "Ж";
    MT_EQ(parsed->asString(), expected);
    MT_EQ(parseJson(dumpJson(*parsed)), parsed);
    MT_CHECK(!parseJson(R"("\q")"));
    MT_CHECK(!parseJson("\"\t\""));
    MT_CHECK(!parseJson(R"("\ux000")"));
}

MT_TEST(json_surrogate_pairs) {
    MT_EQ(parseJson(R"("\uD83D\uDE03")"), std::optional<Json>(Json("\xF0\x9F\x98\x83")));
    MT_CHECK(!parseJson(R"("\uD83D")"));
    MT_CHECK(!parseJson(R"("\uDE03")"));
    MT_CHECK(!parseJson(R"("\uD83D\u0041")"));
}

MT_TEST(json_int64_limits) {
    const auto min = parseJson("-9223372036854775808");
    const auto max = parseJson("9223372036854775807");
    MT_CHECK(min && max && min->isInt() && max->isInt());
    MT_EQ(min->asInt(), std::numeric_limits<std::int64_t>::min());
    MT_EQ(max->asInt(), std::numeric_limits<std::int64_t>::max());
    MT_EQ(dumpJson(*max), "9223372036854775807");
    MT_CHECK(!parseJson("-9223372036854775809"));
    MT_CHECK(!parseJson("9223372036854775808"));
}

MT_TEST(json_depth_limit_is_64) {
    const auto array = [](std::size_t count) {
        return std::string(count, '[') + '0' + std::string(count, ']');
    };
    MT_CHECK(parseJson(array(64)));
    MT_CHECK(!parseJson(array(65)));
    std::string nested;
    for (int i = 0; i < 64; ++i) nested += R"({"k":)";
    MT_CHECK(parseJson(nested + "[]" + std::string(64, '}')) == std::nullopt);
    MT_CHECK(parseJson(nested + "null" + std::string(64, '}')));
}

MT_TEST(json_rejects_trailing_garbage) {
    std::string error;
    MT_CHECK(!parseJson("{} []", &error));
    MT_CHECK(!error.empty());
    MT_CHECK(!parseJson(std::string("true\0", 5), &error));
    MT_CHECK(parseJson(" {} \r\n\t", &error));
    MT_CHECK(error.empty());
}

MT_TEST(json_rejects_invalid_utf8) {
    for (const std::string_view bad : {"\x80", "\xC0\xAF", "\xED\xA0\x80", "\xF4\x90\x80\x80", "\xE2\x82"}) {
        std::string error;
        MT_CHECK(!parseJson('"' + std::string(bad) + '"', &error));
        MT_EQ(error, "Invalid UTF-8");
    }
}

MT_TEST(json_rejects_malformed_numbers_and_members) {
    for (const std::string_view bad : {"01", "1.", "1e+", "+3", "1e9999", "[1,]", R"({"x":1,})", R"({"x":1,"x":2})"}) {
        MT_CHECK(!parseJson(bad));
    }
}
