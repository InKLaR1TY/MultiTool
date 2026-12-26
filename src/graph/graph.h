#pragma once

#include "engines/engines.h"

#include <cstdint>
#include <deque>
#include <memory>

namespace mt {

inline constexpr std::size_t maxRouteSteps = 3;

struct StepInput {
    std::filesystem::path source;
    std::string from, to;
    std::filesystem::path outputDirectory;
    Json params;
    EngineSet engines;
    std::stop_token stop;
    std::function<void(const ActionProgress&)> progress;
};

struct StepResult {
    std::vector<std::filesystem::path> outputs;
    std::vector<Notice> notices;
    std::string errorKey, errorDetail;
    bool cancelled = false;
    std::shared_ptr<const std::string> log;
};

using ConvertStep = std::function<StepResult(const StepInput&)>;

struct Edge {
    std::string from, to;
    int quality = 100;
    int cost = 1;
    std::vector<std::string> engines;
    bool multipleOutputs = false;
    std::vector<std::string> notices;
    ConvertStep run;
};

struct Route {
    std::vector<const Edge*> steps;
    std::int64_t score = 0;
    int cost = 0;

    double quality() const;
    std::vector<std::string> engines() const;
};

struct Target {
    std::string format;
    std::vector<std::string> missingEngines;
    std::size_t steps = 0;
    std::int64_t score = 0;
    int cost = 0;

    bool available() const { return missingEngines.empty(); }
    double quality() const;
};

class ConversionGraph {
public:
    void add(Edge edge);
    const std::deque<Edge>& edges() const { return edges_; }
    const std::vector<std::string>& formats() const { return formats_; }
    std::vector<const Edge*> edgesBetween(std::string_view from, std::string_view to) const;
    std::vector<Route> routes(std::string_view from, std::string_view to, const EngineSet& engines,
        std::size_t maxSteps = maxRouteSteps) const;
    std::vector<Target> targets(const std::vector<std::string>& formats, const EngineSet& engines,
        std::size_t maxSteps = maxRouteSteps) const;

private:
    std::vector<Route> walk(std::string_view from, const EngineSet* engines, std::size_t maxSteps) const;

    std::deque<Edge> edges_;
    std::vector<std::string> formats_;
    std::map<std::string, std::vector<std::size_t>, std::less<>> outgoing_;
};

}
