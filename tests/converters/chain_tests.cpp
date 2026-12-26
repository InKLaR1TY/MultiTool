#include "archive/archive.h"
#include "automation/run.h"
#include "convert/convert.h"
#include "converters/chain.h"
#include "converters/converters.h"
#include "documents/support.h"
#include "shared/strings.h"

#include <algorithm>
#include <fstream>
#include <set>

namespace {

using documents_test::Folder;
using namespace mt;

ActionRegistry& steps() {
    static ActionRegistry registry;
    static const bool ready = [] {
        converters::install();
        registerFileActions(registry);
        return true;
    }();
    (void)ready;
    return registry;
}

Chain chain(std::vector<ChainStep> list) { return {"user.00000001", "Для сайта", ContextKind::Files, std::move(list)}; }
ChainStep convert(std::string to) { return {"file.convert", Json::Object{{"to", std::move(to)}}}; }
const ChainStep pack{"archive.create", Json::Object{{"format", "zip"}}};

void save(const std::filesystem::path& file, std::string_view text) { std::ofstream(file, std::ios::binary) << text; }

ActionContext files(std::vector<std::filesystem::path> list) {
    ActionContext context;
    context.kind = ContextKind::Files;
    for (const auto& file : list) context.files.push_back(file.native());
    return context;
}

std::set<std::wstring> names(const std::filesystem::path& folder) {
    std::set<std::wstring> result;
    for (const auto& entry : std::filesystem::directory_iterator(folder)) result.insert(entry.path().filename().native());
    return result;
}

std::set<std::wstring> packed(const std::filesystem::path& file, const std::filesystem::path& to) {
    ActionContext context = files({file});
    context.outputDirectory = to;
    std::filesystem::create_directories(to);
    const auto done = steps().run("archive.extract", context, Json::Object{});
    MT_CHECK(done.ok && done.outputs.size() == 1);
    if (!std::filesystem::is_directory(done.outputs.front())) return {done.outputs.front().filename().native()};
    return names(done.outputs.front());
}

}

MT_TEST(chain_converts_all_files_and_packs_them_once) {
    const Folder folder;
    const std::filesystem::path place = folder / L"Отчёты";
    std::filesystem::create_directories(place);
    save(place / L"a.csv", "id;name\r\n1;Иван\r\n");
    save(place / L"a.tsv", "id\tname\r\n2\tПётр\r\n");
    save(place / L"b.csv", "id;name\r\n3;Анна\r\n");
    const auto before = names(place);
    const auto done = converters::runFileChain(chain({convert("json"), pack}), steps(), files({place / L"a.csv", place / L"a.tsv", place / L"b.csv"}));
    MT_EQ(done.errorKey, "");
    MT_CHECK(done.ok && done.outputs.size() == 1 && done.outputs[0].filename() == L"Отчёты.zip" && done.notices.empty());
    auto after = before;
    after.insert(L"Отчёты.zip");
    MT_CHECK(names(place) == after);
    MT_CHECK(packed(done.outputs[0], folder / L"out") == std::set<std::wstring>({L"a.json", L"a (2).json", L"b.json"}));
}

MT_TEST(chain_keeps_the_originals_and_free_names) {
    const Folder folder;
    save(folder / L"a.csv", "id;name\r\n1;Иван\r\n");
    save(folder / L"a.json", "{}");
    const auto done = converters::runFileChain(chain({convert("tsv"), convert("json")}), steps(), files({folder / L"a.csv"}));
    MT_CHECK(done.ok && done.outputs.size() == 1 && done.outputs[0].filename() == L"a - Для сайта.json");
    MT_EQ(documents_test::readFile(folder / L"a.json"), "{}");
    MT_CHECK(names(folder / L"") == std::set<std::wstring>({L"a.csv", L"a.json", L"a - Для сайта.json"}));
    const auto same = converters::runFileChain(chain({convert("csv")}), steps(), files({folder / L"a.csv"}));
    MT_CHECK(!same.ok && same.errorKey == "automation.error.nothing");
    const auto copied = converters::runFileChain(chain({convert("csv"), pack}), steps(), files({folder / L"a.csv"}));
    MT_CHECK(copied.ok && std::filesystem::exists(folder / L"a.csv") && packed(copied.outputs[0], folder / L"out") == std::set<std::wstring>({L"a.csv"}));
}

MT_TEST(chain_names_the_step_that_failed) {
    const Folder folder;
    save(folder / L"good.json", "{\"a\":1}");
    save(folder / L"bad.json", "{broken");
    const auto alone = converters::runFileChain(chain({convert("yaml"), pack}), steps(), files({folder / L"bad.json"}));
    MT_CHECK(!alone.ok && alone.errorKey == "automation.error.step" && alone.errorDetail.starts_with("1. "));
    const auto both = converters::runFileChain(chain({convert("yaml"), pack}), steps(), files({folder / L"good.json", folder / L"bad.json"}));
    MT_CHECK(both.ok && both.notices.size() == 1 && both.notices[0].key == "automation.chain.lost" && both.notices[0].detail.starts_with("bad (1. "));
}

MT_TEST(chain_stops_and_leaves_nothing_behind) {
    const Folder folder;
    save(folder / L"a.csv", "id;name\r\n1;Иван\r\n");
    std::stop_source stop;
    auto context = files({folder / L"a.csv"});
    context.stop = stop.get_token();
    double last = 0;
    context.progress = [&](const ActionProgress& progress) { last = progress.fraction.value_or(0); stop.request_stop(); };
    const auto done = converters::runFileChain(chain({pack, {"archive.extract", Json::Object{}}, pack}), steps(), context);
    MT_CHECK(done.cancelled && last < 0.7);
    MT_CHECK(names(folder / L"") == std::set<std::wstring>({L"a.csv"}));
}

MT_TEST(chain_is_checked_before_the_start) {
    MT_CHECK(!chainProblem(chain({{"image.resize", Json::Object{{"size", "1280"}}}, convert("webp"), pack}), steps()));
    MT_EQ(chainProblem(chain({convert("pdf"), {"image.resize", Json::Object{{"size", "1280"}}}}), steps())->key, "automation.error.step_type");
    MT_EQ(chainProblem(chain({{"image.resize", Json::Object{{"size", "7"}}}}), steps())->key, "automation.error.step_params");
    MT_EQ(chainProblem(chain({{"pdf.protect", Json::Object{{"password", "x"}}}}), steps())->key, "automation.error.step_unknown");
    MT_EQ(chainProblem(chain({{"image.watermark", Json::Object{}}}), steps())->detail, "text");
}
