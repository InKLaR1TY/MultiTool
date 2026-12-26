#include "support.h"

#include "tools/helpers/currency.h"

using namespace mt;
using mt::test::call;
using mt::test::clean;
using mt::test::refusal;

namespace {

const std::string sample =
    "<?xml version=\"1.0\" encoding=\"windows-1251\"?><ValCurs Date=\"24.12.2026\" name=\"Foreign Currency Market\">"
    "<Valute ID=\"R01235\"><NumCode>840</NumCode><CharCode>USD</CharCode><Nominal>1</Nominal><Name>\xC4\xEE\xEB\xEB\xE0\xF0 \xD1\xD8\xC0</Name><Value>80,1234</Value><VunitRate>80,1234</VunitRate></Valute>"
    "<Valute ID=\"R01820\"><NumCode>392</NumCode><CharCode>JPY</CharCode><Nominal>100</Nominal><Name>\xC8\xE5\xED</Name><Value>51,5</Value><VunitRate>0,515</VunitRate></Valute>"
    "<Valute ID=\"R0\"><CharCode>BAD</CharCode><Nominal>0</Nominal><Name>x</Name><Value>1,0</Value></Valute>"
    "<Valute ID=\"R1\"><CharCode>BAE</CharCode><Nominal>1</Nominal><Name>x</Name><Value>1,0,0</Value></Valute></ValCurs>";

struct Source {
    std::function<std::string(std::stop_token)> before = helpers::ratesSource();
    ~Source() { helpers::ratesSource() = before; }
};

void forget() {
    std::error_code error;
    std::filesystem::remove(localDataDir() / L"currency.json", error);
}

}

MT_TEST(rates_are_read_from_the_bank_answer) {
    const auto rates = helpers::parseRates(sample);
    MT_CHECK(rates.has_value());
    MT_EQ((*rates)["date"].asString(), "2026-12-24");
    const auto& list = (*rates)["rates"].asArray();
    MT_EQ(list.size(), 2u);
    MT_EQ(list[0]["name"].asString(), "Доллар США");
    MT_EQ(list[0]["value"].asString(), "80.1234");
    MT_EQ(list[1]["nominal"].asString(), "100");
    for (const auto* broken : {"", "<html>", "<ValCurs Date=\"24.12.2026\"></ValCurs>", "<ValCurs Date=\"24/12/2026\"><Valute ID=\"1\"><CharCode>USD</CharCode><Nominal>1</Nominal><Value>1</Value></Valute>"}) MT_CHECK(!helpers::parseRates(broken));
    for (std::size_t size = 0; size < sample.size(); ++size) helpers::parseRates(std::string_view(sample).substr(0, size));
}

MT_TEST(rates_are_kept_for_a_day_and_without_network) {
    clean();
    forget();
    const Source source;
    int asked = 0;
    helpers::ratesSource() = [&](std::stop_token) -> std::string { ++asked; throw web::ToolError("network"); };
    MT_EQ(refusal("help.currency.rates"), "network");
    helpers::ratesSource() = [&](std::stop_token) { ++asked; return sample; };
    MT_EQ(call("help.currency.rates")["date"].asString(), "2026-12-24");
    call("help.currency.rates");
    MT_EQ(asked, 2);
    helpers::ratesSource() = [&](std::stop_token) { ++asked; return std::string("<html>"); };
    const auto kept = call("help.currency.rates", Json::Object{{"refresh", true}});
    MT_EQ(asked, 3);
    MT_EQ(kept["problem"].asString(), "answer");
    MT_EQ(kept["rates"].asArray().size(), 2u);
    MT_CHECK(call("help.currency.rates")["problem"].isNull());
    auto old = *parseJson(*readFile(localDataDir() / L"currency.json"));
    old["fetched"] = old["fetched"].asInt() - 25 * 60 * 60;
    MT_CHECK(writeFileAtomic(localDataDir() / L"currency.json", dumpJson(old)));
    helpers::ratesSource() = [&](std::stop_token) { ++asked; return sample; };
    call("help.currency.rates");
    MT_EQ(asked, 4);
    forget();
}
