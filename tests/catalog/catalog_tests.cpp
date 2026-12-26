#include "catalog/catalog.h"
#include "convert/formats.h"
#include "engines/engines.h"
#include "shared/modules.h"
#include "shared/paths.h"
#include "test.h"

#include <algorithm>
#include <stdexcept>

namespace {

using namespace std::chrono_literals;

struct Built {
    mt::ActionRegistry registry;
    mt::ConversionGraph graph;
};

const Built& built() {
    static const Built value = [] {
        Built result;
        mt::registerAll(result.registry, result.graph);
        return result;
    }();
    return value;
}

const mt::Json* actionById(const mt::Json& catalog, std::string_view id) {
    for (const auto& action : catalog["actions"].asArray()) {
        if (action["id"].asString() == id) return &action;
    }
    return nullptr;
}

mt::ActionResult succeed(const mt::ActionContext&, const mt::Json&) {
    return {true, "done", {}, {}};
}

std::filesystem::path scratch(std::wstring_view name) {
    const auto path = std::filesystem::temp_directory_path() /
        (L"mt-catalog-tests-" + std::to_wstring(GetCurrentProcessId())) / name;
    std::filesystem::remove_all(path);
    std::filesystem::create_directories(path);
    return path;
}

bool invalid(mt::ActionInfo info) {
    mt::ActionRegistry registry;
    try {
        registry.add(std::move(info), succeed);
    } catch (const std::invalid_argument&) {
        return registry.all().empty();
    }
    return false;
}

}

MT_TEST(catalog_registers_every_library) {
    const auto& [registry, graph] = built();
    MT_CHECK(registry.find("file.convert") != nullptr);
    MT_CHECK(registry.find("file.hash") != nullptr);
    MT_CHECK(registry.find("text.layout") != nullptr);
    MT_CHECK(!graph.edges().empty());
    MT_EQ(graph.edges().size(), mt::convert::stageGraph().edges().size());
}

MT_TEST(catalog_graph_matches_stage_one_routes) {
    const auto& graph = mt::convert::stageGraph();
    for (const auto& from : mt::convert::allFormats()) {
        for (const auto& to : mt::convert::allFormats()) {
            const auto edges = graph.edgesBetween(from.id, to.id);
            MT_EQ(edges.empty(), !mt::convert::hasRoute(from, to));
            if (edges.empty()) continue;
            MT_EQ(edges.size(), std::size_t{1});
            const auto& needed = edges.front()->engines;
            const bool own = std::ranges::find(needed, "ffmpeg") == needed.end();
            if ((from.wic && to.wic) || from.id == "docx") MT_CHECK(needed.empty() || to.id == "pdf");
            if (from.media == mt::convert::Media::Video || from.media == mt::convert::Media::Audio) MT_CHECK(!own);
            MT_CHECK(static_cast<bool>(edges.front()->run));
            MT_EQ(mt::needsFfmpeg(from.id, to.id), !own);
        }
    }
}

MT_TEST(catalog_one_step_targets_match_stage_one_rules) {
    const auto& graph = mt::convert::stageGraph();
    const mt::EngineSet withFfmpeg{{"ffmpeg", L"C:\\ffmpeg.exe"}, {"pdfium", L"C:\\pdfium.dll"},
        {"imagemagick", L"C:\\magick.exe"}, {"resvg", L"C:\\resvg.exe"}, {"7zip-extra", L"C:\\7za.exe"}};
    for (const auto& from : mt::convert::allFormats()) {
        const std::vector<std::string> inputs{std::string(from.id)};
        const auto bare = graph.targets(inputs, {}, 1);
        const auto full = graph.targets(inputs, withFfmpeg, 1);
        for (const auto& to : mt::convert::allFormats()) {
            const auto inBare = std::ranges::find(bare, std::string(to.id), &mt::Target::format);
            const auto inFull = std::ranges::find(full, std::string(to.id), &mt::Target::format);
            const bool route = mt::convert::hasRoute(from, to);
            MT_EQ(inFull != full.end() && inFull->available(), route);
            MT_EQ(inBare != bare.end() && inBare->available(), route && graph.edgesBetween(from.id, to.id).front()->engines.empty());
        }
    }
}

MT_TEST(catalog_json_lists_actions_edges_and_engines) {
    const auto& [registry, graph] = built();
    const auto catalog = mt::catalogJson(registry, graph);
    MT_EQ(catalog["version"].asInt(), 1);
    MT_EQ(catalog["actions"].asArray().size(), registry.all().size());
    MT_EQ(catalog["edges"].asArray().size(), graph.edges().size());
    std::vector<std::string> ids;
    for (const auto& action : catalog["actions"].asArray()) ids.push_back(action["id"].asString());
    std::ranges::sort(ids);
    MT_CHECK(std::ranges::adjacent_find(ids) == ids.end());

    std::vector<std::string> engines;
    for (const auto& engine : catalog["engines"].asArray()) engines.push_back(engine["id"].asString());
    MT_CHECK(std::ranges::find(engines, std::string("ffmpeg")) != engines.end());
    for (const auto& edge : catalog["edges"].asArray()) {
        for (const auto& engine : edge["engines"].asArray())
            MT_CHECK(std::ranges::find(engines, engine.asString()) != engines.end());
    }

    const auto* convert = actionById(catalog, "file.convert");
    MT_CHECK(convert != nullptr);
    if (!convert) return;
    MT_EQ((*convert)["group"].asString(), "file");
    MT_EQ((*convert)["accepts"].asString(), "files");
    MT_EQ((*convert)["ui"].asString(), "none");
    MT_EQ((*convert)["batch"].asString(), "each");
    MT_EQ((*convert)["host"].asString(), "worker");
    MT_EQ((*convert)["params"].asArray().size(), std::size_t{1});
    MT_EQ((*convert)["params"].asArray().front()["id"].asString(), "to");
    const auto& first = catalog["edges"].asArray().front();
    MT_CHECK(first["quality"].isInt() && first["cost"].isInt() && first["multipleOutputs"].isBool());
}

MT_TEST(catalog_hides_secret_defaults) {
    mt::ActionRegistry registry;
    mt::ActionInfo info;
    info.id = "demo.secret";
    info.group = "demo";
    info.ui = "form";
    info.batch = "all";
    mt::ActionParam key;
    key.id = "key";
    key.type = "password";
    key.defaultValue = "hidden";
    key.secret = true;
    key.required = true;
    mt::ActionParam size;
    size.id = "size";
    size.type = "number";
    size.defaultValue = 5;
    size.min = 1;
    size.max = 10;
    size.unit = "px";
    info.params = {key, size};
    registry.add(info, succeed);
    const auto catalog = mt::catalogJson(registry, {});
    const auto* action = actionById(catalog, "demo.secret");
    MT_CHECK(action != nullptr);
    if (!action) return;
    const auto& params = (*action)["params"].asArray();
    MT_CHECK(params[0]["default"].isNull());
    MT_CHECK(params[0]["secret"].asBool() && params[0]["required"].asBool());
    MT_EQ(params[1]["default"].asInt(), 5);
    MT_CHECK(params[1]["step"].isNull());
    MT_EQ(params[1]["unit"].asString(), "px");
    MT_EQ((*action)["ui"].asString(), "form");
    MT_EQ((*action)["batch"].asString(), "all");
    MT_CHECK(mt::dumpJson(catalog).find("hidden") == std::string::npos);
}

MT_TEST(catalog_registry_checks_new_fields) {
    mt::ActionInfo plain;
    plain.id = "demo.plain";
    MT_CHECK(!invalid(plain));
    auto noUi = plain;
    noUi.ui.clear();
    MT_CHECK(invalid(noUi));
    auto badBatch = plain;
    badBatch.batch = "some";
    MT_CHECK(invalid(badBatch));
    MT_EQ(mt::actionGroup(plain), "demo");
    auto grouped = plain;
    grouped.group = "tools";
    MT_EQ(mt::actionGroup(grouped), "tools");
    plain.id = "single";
    MT_EQ(mt::actionGroup(plain), "single");
}

MT_TEST(catalog_registry_honours_stop) {
    mt::ActionRegistry registry;
    mt::ActionInfo info;
    info.id = "demo.run";
    registry.add(info, succeed);
    MT_CHECK(registry.run("demo.run", {}, {}).ok);
    std::stop_source stop;
    stop.request_stop();
    mt::ActionContext context;
    context.stop = stop.get_token();
    const auto result = registry.run("demo.run", context, {});
    MT_CHECK(result.cancelled && !result.ok);
    MT_EQ(registry.all().size(), std::size_t{1});
}

MT_TEST(catalog_text_round_trips) {
    const auto parsed = mt::parseJson(mt::catalogText());
    MT_CHECK(parsed && (*parsed)["actions"].isArray());
    if (parsed) MT_EQ((*parsed)["actions"].asArray().size(), built().registry.all().size());
}

MT_TEST(catalog_write_needs_absolute_file) {
    std::string error;
    MT_CHECK(!mt::writeCatalog(L"catalog.json", &error));
    MT_EQ(error, "catalog.path");
    const auto file = scratch(L"write") / L"catalog.json";
    MT_CHECK(mt::writeCatalog(file, &error));
    MT_CHECK(mt::parseJson(mt::readFile(file).value_or("")).has_value());
}

MT_TEST(catalog_worker_dumps_catalog) {
    const auto file = scratch(L"worker") / L"catalog.json";
    const auto worker = mt::executableDir() / L"mt-worker.exe";
    const auto result = mt::runEngine(worker, {L"--dump-catalog", file.native()}, {}, 30s);
    MT_CHECK(result.error.empty() && !result.cancelled);
    MT_EQ(result.exitCode, DWORD{0});
    const auto parsed = mt::parseJson(mt::readFile(file).value_or(""));
    MT_CHECK(parsed && (*parsed)["edges"].isArray() && !(*parsed)["edges"].asArray().empty());
    MT_EQ(mt::runEngine(worker, {L"--dump-catalog", L"relative.json"}, {}, 30s).exitCode, DWORD{1});
    MT_EQ(mt::runEngine(worker, {L"--unknown", file.native()}, {}, 30s).exitCode, DWORD{2});
}

MT_TEST(every_action_belongs_to_a_module) {
    const auto modules = mt::loadModules(mt::assetsDir());
    MT_CHECK(modules);
    mt::ModuleSelection listed;
    for (const auto& group : modules->groups) for (const auto& item : group.items) listed.insert(item.actions.begin(), item.actions.end());
    for (const auto* info : built().registry.all()) {
        MT_CHECK(listed.contains(info->id));
        for (const auto& group : modules->groups) for (const auto& item : group.items)
            if (item.id == info->id) for (const auto& engine : info->engines) MT_CHECK(std::ranges::find(item.engines, engine) != item.engines.end() || std::ranges::find(item.optional, engine) != item.optional.end());
    }
}
