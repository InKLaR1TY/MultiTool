#include "formats.h"

#include <algorithm>

namespace mt {
namespace convert {
namespace {

bool lossy(const Format& to) {
    constexpr std::string_view formats[] = {"jpg", "webp", "gif", "mp3", "ogg", "m4a", "mp4", "mov", "mkv", "webm", "avi", "txt", "md", "csv", "tsv", "ini", "rtf", "avif"};
    return std::ranges::find(formats, to.id) != std::end(formats);
}

int cost(const Format& from, const Format& to) {
    if (!isMedia(from) || !isMedia(to)) return to.id == "pdf" ? 3 : 1;
    if (from.wic && to.wic) return 1;
    return to.media == Media::Image ? 2 : 10;
}

StepResult step(const StepInput& input) {
    const auto engine = input.engines.find("ffmpeg");
    const auto ffmpeg = engine == input.engines.end() ? std::filesystem::path{} : engine->second;
    std::optional<std::filesystem::path> folder;
    if (!input.outputDirectory.empty()) folder = input.outputDirectory;
    const auto& progress = input.progress;
    auto converted = convertFile(input.source, input.to, ffmpeg, input.stop, [&progress](ConvertProgress value) {
        if (progress) progress({value.fraction, value.secondsRemaining, {}});
    }, folder);
    StepResult result;
    result.errorKey = std::move(converted.errorKey);
    result.errorDetail = std::move(converted.errorDetail);
    result.cancelled = converted.cancelled;
    result.log = std::move(converted.log);
    if (!converted.output.empty()) result.outputs.push_back(std::move(converted.output));
    for (auto& page : converted.morePages) result.outputs.push_back(std::move(page));
    if (!converted.warningKey.empty()) result.notices.push_back({std::move(converted.warningKey), std::move(converted.warningDetail)});
    return result;
}

}

EngineSet enginesFrom(const std::vector<std::string>& inputs, std::string_view target) {
    std::vector<std::string> needed;
    for (const auto& edge : stageGraph().edges()) {
        if (std::ranges::find(inputs, edge.from) == inputs.end() || (!target.empty() && edge.to != target)) continue;
        for (const auto& id : edge.engines) if (id != "ffmpeg" && std::ranges::find(needed, id) == needed.end()) needed.push_back(id);
    }
    return availableEngines(needed);
}

void addEdges(ConversionGraph& graph) {
    for (const auto& from : allFormats()) {
        for (const auto& to : allFormats()) {
            if (!hasRoute(from, to)) continue;
            std::vector<std::string> engines;
            if (from.media == Media::Picture || to.media == Media::Picture) {
                engines.emplace_back("imagemagick");
                if (from.id == "svg") engines.emplace_back("resvg");
                if (to.id == "pdf") engines.emplace_back("pdfium");
            } else if (from.id == "pdf" || (isMedia(from) && !isMedia(to))) engines.emplace_back("pdfium");
            else if (isMedia(from) && !(from.wic && to.wic)) engines.emplace_back("ffmpeg");
            const bool pages = to.media == Media::Image && (from.id == "tiff" || from.id == "ico" || from.id == "pdf");
            graph.add({std::string(from.id), std::string(to.id), lossy(to) ? 90 : 100, cost(from, to),
                std::move(engines), pages, {}, step});
        }
    }
}

const ConversionGraph& stageGraph() {
    static const ConversionGraph graph = [] {
        ConversionGraph built;
        addEdges(built);
        return built;
    }();
    return graph;
}

}

void registerConvert(ActionRegistry& registry, ConversionGraph& graph) {
    registerFileActions(registry);
    convert::addEdges(graph);
}

}
