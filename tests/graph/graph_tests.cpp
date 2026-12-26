#include "graph/graph.h"
#include "test.h"

#include <algorithm>
#include <stdexcept>

namespace {

mt::Edge edge(std::string from, std::string to, int quality = 100, int cost = 1, std::vector<std::string> engines = {}) {
    return {std::move(from), std::move(to), quality, cost, std::move(engines), false, {}, {}};
}

std::vector<std::string> formatsOf(const mt::Route& route) {
    std::vector<std::string> formats{route.steps.front()->from};
    for (const auto* step : route.steps) formats.push_back(step->to);
    return formats;
}

bool rejected(mt::Edge value) {
    mt::ConversionGraph graph;
    try {
        graph.add(std::move(value));
    } catch (const std::invalid_argument&) {
        return graph.edges().empty();
    }
    return false;
}

const mt::EngineSet none;

}

MT_TEST(graph_rejects_invalid_edges) {
    MT_CHECK(rejected(edge("png", "png")));
    MT_CHECK(rejected(edge("", "png")));
    MT_CHECK(rejected(edge("png", "")));
    MT_CHECK(rejected(edge("p ng", "jpg")));
    MT_CHECK(rejected(edge("png", "jpg\n")));
    MT_CHECK(rejected(edge("png", "jpg", 0)));
    MT_CHECK(rejected(edge("png", "jpg", 101)));
    MT_CHECK(rejected(edge("png", "jpg", 100, -1)));
    MT_CHECK(rejected(edge("png", "jpg", 100, 1, {""})));
    MT_CHECK(!rejected(edge("png", "jpg", 1, 0, {"ffmpeg"})));
}

MT_TEST(graph_keeps_formats_in_order_of_first_use) {
    mt::ConversionGraph graph;
    graph.add(edge("png", "jpg"));
    graph.add(edge("gif", "png"));
    graph.add(edge("jpg", "gif"));
    MT_EQ(graph.formats(), (std::vector<std::string>{"png", "jpg", "gif"}));
    MT_EQ(graph.edges().size(), std::size_t{3});
}

MT_TEST(graph_edges_between_lists_parallel_edges) {
    mt::ConversionGraph graph;
    graph.add(edge("a", "b", 100, 1));
    graph.add(edge("a", "b", 90, 1, {"x"}));
    graph.add(edge("a", "c"));
    MT_EQ(graph.edgesBetween("a", "b").size(), std::size_t{2});
    MT_EQ(graph.edgesBetween("a", "b").back()->quality, 90);
    MT_CHECK(graph.edgesBetween("b", "a").empty());
    MT_CHECK(graph.edgesBetween("z", "a").empty());
}

MT_TEST(graph_routes_prefer_quality_then_cost) {
    mt::ConversionGraph graph;
    graph.add(edge("a", "b", 100, 5));
    graph.add(edge("a", "c", 90, 1));
    graph.add(edge("c", "b", 100, 1));
    graph.add(edge("a", "d", 100, 1));
    graph.add(edge("d", "b", 100, 1));
    const auto routes = graph.routes("a", "b", none);
    MT_EQ(routes.size(), std::size_t{3});
    if (routes.size() != 3) return;
    MT_EQ(formatsOf(routes[0]), (std::vector<std::string>{"a", "d", "b"}));
    MT_EQ(formatsOf(routes[1]), (std::vector<std::string>{"a", "b"}));
    MT_EQ(formatsOf(routes[2]), (std::vector<std::string>{"a", "c", "b"}));
    MT_EQ(routes[0].cost, 2);
    MT_EQ(routes[2].score, std::int64_t{900'000});
}

MT_TEST(graph_quality_is_the_product_of_steps) {
    mt::ConversionGraph graph;
    graph.add(edge("a", "b", 90));
    graph.add(edge("b", "c", 90));
    graph.add(edge("c", "d", 50));
    const auto routes = graph.routes("a", "d", none);
    MT_EQ(routes.size(), std::size_t{1});
    if (routes.empty()) return;
    MT_EQ(routes.front().score, std::int64_t{405'000});
    MT_CHECK(routes.front().quality() > 0.4049 && routes.front().quality() < 0.4051);
}

MT_TEST(graph_routes_have_three_steps_at_most) {
    mt::ConversionGraph graph;
    graph.add(edge("a", "b"));
    graph.add(edge("b", "c"));
    graph.add(edge("c", "d"));
    graph.add(edge("d", "e"));
    MT_EQ(graph.routes("a", "d", none).size(), std::size_t{1});
    MT_CHECK(graph.routes("a", "e", none).empty());
    MT_CHECK(graph.routes("a", "e", none, 10).empty());
    MT_CHECK(graph.routes("a", "c", none, 1).empty());
    MT_EQ(graph.routes("a", "b", none, 1).size(), std::size_t{1});
    MT_CHECK(graph.routes("a", "b", none, 0).empty());
}

MT_TEST(graph_routes_never_revisit_a_format) {
    mt::ConversionGraph graph;
    graph.add(edge("a", "b"));
    graph.add(edge("b", "a"));
    graph.add(edge("b", "c"));
    graph.add(edge("c", "a"));
    MT_EQ(graph.routes("a", "c", none).size(), std::size_t{1});
    MT_CHECK(graph.routes("a", "a", none).empty());
}

MT_TEST(graph_routes_need_their_engines) {
    mt::ConversionGraph graph;
    graph.add(edge("a", "b", 100, 1, {"x"}));
    graph.add(edge("b", "c", 100, 1, {"y", "x"}));
    MT_CHECK(graph.routes("a", "b", none).empty());
    const mt::EngineSet x{{"x", L"C:\\x.exe"}};
    MT_EQ(graph.routes("a", "b", x).size(), std::size_t{1});
    MT_CHECK(graph.routes("a", "c", x).empty());
    const mt::EngineSet both{{"x", L"C:\\x.exe"}, {"y", L"C:\\y.exe"}};
    const auto routes = graph.routes("a", "c", both);
    MT_EQ(routes.size(), std::size_t{1});
    if (!routes.empty()) MT_EQ(routes.front().engines(), (std::vector<std::string>{"x", "y"}));
}

MT_TEST(graph_targets_intersect_inputs) {
    mt::ConversionGraph graph;
    graph.add(edge("png", "jpg"));
    graph.add(edge("png", "pdf", 100, 1, {"x"}));
    graph.add(edge("gif", "jpg"));
    graph.add(edge("gif", "png"));
    const auto targets = graph.targets({"png", "gif"}, none);
    MT_EQ(targets.size(), std::size_t{2});
    if (targets.size() != 2) return;
    MT_EQ(targets[0].format, "jpg");
    MT_CHECK(targets[0].available());
    MT_EQ(targets[0].steps, std::size_t{1});
    MT_EQ(targets[1].format, "pdf");
    MT_EQ(targets[1].missingEngines, (std::vector<std::string>{"x"}));
    MT_EQ(targets[1].steps, std::size_t{2});
    MT_EQ(graph.targets({"png", "png"}, none).size(), std::size_t{2});
    MT_CHECK(graph.targets({}, none).empty());
    MT_CHECK(graph.targets({"zip"}, none).empty());
    MT_EQ(graph.targets({"gif"}, none, 1).size(), std::size_t{2});
}

MT_TEST(graph_targets_prefer_available_routes) {
    mt::ConversionGraph graph;
    graph.add(edge("a", "b", 100, 1, {"x"}));
    graph.add(edge("a", "c"));
    graph.add(edge("c", "b", 50));
    const auto targets = graph.targets({"a"}, none);
    const auto found = std::ranges::find(targets, std::string("b"), &mt::Target::format);
    MT_CHECK(found != targets.end());
    if (found == targets.end()) return;
    MT_CHECK(found->available());
    MT_EQ(found->score, std::int64_t{500'000});
    MT_EQ(found->steps, std::size_t{2});
    const mt::EngineSet x{{"x", L"C:\\x.exe"}};
    const auto direct = graph.targets({"a"}, x);
    const auto best = std::ranges::find(direct, std::string("b"), &mt::Target::format);
    MT_CHECK(best != direct.end() && best->score == 1'000'000 && best->steps == 1);
}

MT_TEST(graph_dense_walk_stays_bounded) {
    mt::ConversionGraph graph;
    constexpr int count = 30;
    for (int from = 0; from < count; ++from) {
        for (int to = 0; to < count; ++to) {
            if (from != to) graph.add(edge("f" + std::to_string(from), "f" + std::to_string(to)));
        }
    }
    const auto routes = graph.routes("f0", "f1", none);
    MT_EQ(routes.size(), std::size_t{1 + 28 + 28 * 27});
    if (!routes.empty()) MT_EQ(routes.front().steps.size(), std::size_t{1});
    MT_EQ(graph.targets({"f0", "f1"}, none).size(), std::size_t{count - 2});
}
