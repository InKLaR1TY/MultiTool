#include "graph.h"

#include <algorithm>
#include <stdexcept>

namespace mt {
namespace {

constexpr std::int64_t fullScore = 1'000'000;

bool usable(const Edge& edge, const EngineSet* engines) {
    return !engines || std::ranges::all_of(edge.engines, [&](const std::string& id) { return engines->contains(id); });
}

bool better(const Route& left, const Route& right) {
    if (left.score != right.score) return left.score > right.score;
    if (left.cost != right.cost) return left.cost < right.cost;
    return left.steps.size() < right.steps.size();
}

std::vector<std::string> missingEngines(const Route& route, const EngineSet& engines) {
    std::vector<std::string> missing;
    for (auto& id : route.engines()) {
        if (!engines.contains(id)) missing.push_back(std::move(id));
    }
    std::ranges::sort(missing);
    return missing;
}

bool plainFormat(std::string_view id) {
    return !id.empty() && std::ranges::none_of(id, [](char ch) { return ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n'; });
}

}

double Route::quality() const {
    return static_cast<double>(score) / static_cast<double>(fullScore);
}

std::vector<std::string> Route::engines() const {
    std::vector<std::string> ids;
    for (const auto* step : steps) {
        for (const auto& id : step->engines) {
            if (std::ranges::find(ids, id) == ids.end()) ids.push_back(id);
        }
    }
    return ids;
}

double Target::quality() const {
    return static_cast<double>(score) / static_cast<double>(fullScore);
}

void ConversionGraph::add(Edge edge) {
    if (!plainFormat(edge.from) || !plainFormat(edge.to) || edge.from == edge.to || edge.quality < 1 ||
        edge.quality > 100 || edge.cost < 0 ||
        std::ranges::any_of(edge.engines, [](const std::string& id) { return id.empty(); }))
        throw std::invalid_argument("Invalid conversion edge");
    for (const auto* format : {&edge.from, &edge.to}) {
        if (std::ranges::find(formats_, *format) == formats_.end()) formats_.push_back(*format);
    }
    outgoing_[edge.from].push_back(edges_.size());
    edges_.push_back(std::move(edge));
}

std::vector<const Edge*> ConversionGraph::edgesBetween(std::string_view from, std::string_view to) const {
    std::vector<const Edge*> found;
    const auto it = outgoing_.find(from);
    if (it == outgoing_.end()) return found;
    for (const auto index : it->second) {
        if (edges_[index].to == to) found.push_back(&edges_[index]);
    }
    return found;
}

std::vector<Route> ConversionGraph::walk(std::string_view from, const EngineSet* engines, std::size_t maxSteps) const {
    std::vector<Route> found;
    maxSteps = std::min(maxSteps, maxRouteSteps);
    std::vector<std::string_view> visited{from};
    Route current{{}, fullScore, 0};
    const auto visit = [&](const auto& self, std::string_view format) -> void {
        if (current.steps.size() >= maxSteps) return;
        const auto it = outgoing_.find(format);
        if (it == outgoing_.end()) return;
        for (const auto index : it->second) {
            const auto& edge = edges_[index];
            if (!usable(edge, engines) || std::ranges::find(visited, edge.to) != visited.end()) continue;
            const auto saved = current;
            current.steps.push_back(&edge);
            current.score = current.score * edge.quality / 100;
            current.cost += edge.cost;
            visited.push_back(edge.to);
            found.push_back(current);
            self(self, edge.to);
            visited.pop_back();
            current = saved;
        }
    };
    visit(visit, from);
    return found;
}

std::vector<Route> ConversionGraph::routes(std::string_view from, std::string_view to, const EngineSet& engines,
    std::size_t maxSteps) const {
    auto found = walk(from, &engines, maxSteps);
    std::erase_if(found, [&](const Route& route) { return route.steps.back()->to != to; });
    std::ranges::stable_sort(found, better);
    return found;
}

std::vector<Target> ConversionGraph::targets(const std::vector<std::string>& formats, const EngineSet& engines,
    std::size_t maxSteps) const {
    struct Reach {
        std::map<std::string_view, Route, std::less<>> available;
        std::map<std::string_view, std::pair<std::size_t, Route>, std::less<>> any;
    };
    std::vector<std::string> inputs;
    for (const auto& format : formats) {
        if (std::ranges::find(inputs, format) == inputs.end()) inputs.push_back(format);
    }
    if (inputs.empty()) return {};

    std::vector<Reach> reach(inputs.size());
    for (std::size_t index = 0; index < inputs.size(); ++index) {
        auto& known = reach[index];
        for (auto& route : walk(inputs[index], &engines, maxSteps)) {
            const std::string_view end = route.steps.back()->to;
            const auto it = known.available.find(end);
            if (it == known.available.end()) known.available.emplace(end, std::move(route));
            else if (better(route, it->second)) it->second = std::move(route);
        }
        for (auto& route : walk(inputs[index], nullptr, maxSteps)) {
            const std::string_view end = route.steps.back()->to;
            const auto missing = missingEngines(route, engines).size();
            const auto it = known.any.find(end);
            if (it == known.any.end()) known.any.emplace(end, std::pair{missing, std::move(route)});
            else if (missing < it->second.first || (missing == it->second.first && better(route, it->second.second)))
                it->second = {missing, std::move(route)};
        }
    }

    std::vector<Target> result;
    for (const auto& format : formats_) {
        if (!std::ranges::all_of(reach, [&](const Reach& known) { return known.any.contains(format); })) continue;
        Target target{format, {}, 0, fullScore, 0};
        for (const auto& known : reach) {
            const auto available = known.available.find(format);
            const auto& route = available != known.available.end() ? available->second : known.any.find(format)->second.second;
            if (available == known.available.end()) {
                for (auto& id : missingEngines(route, engines)) {
                    if (std::ranges::find(target.missingEngines, id) == target.missingEngines.end())
                        target.missingEngines.push_back(std::move(id));
                }
            }
            target.steps = std::max(target.steps, route.steps.size());
            target.score = std::min(target.score, route.score);
            target.cost = std::max(target.cost, route.cost);
        }
        std::ranges::sort(target.missingEngines);
        result.push_back(std::move(target));
    }
    return result;
}

}
