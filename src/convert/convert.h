#pragma once

#include "shared/temp_marker.h"
#include "graph/graph.h"
#include "shared/actions.h"

#include <filesystem>
#include <memory>
#include <optional>
#include <stop_token>

namespace mt {

std::filesystem::path extendedPath(const std::filesystem::path& path);
std::string detectFormat(const std::filesystem::path& file);
std::filesystem::path findFfmpeg(std::wstring_view configured = L"");

struct EngineChoice {
    std::filesystem::path path;
    bool configuredRejected = false;
};

EngineChoice chooseFfmpeg(std::wstring_view configured);
bool isConvertTarget(std::string_view target);
bool needsFfmpeg(std::string_view from, std::string_view target);
std::vector<std::string> targetsFor(const std::vector<std::wstring>& files);

struct TargetChoices {
    std::vector<std::string> targets;
    std::string preferred;
};

TargetChoices targetChoices(const std::vector<std::wstring>& files);

struct ConvertOptions {
    std::string target;
    std::optional<std::filesystem::path> folder;
    bool rememberFormat = true;
};

ConvertOptions convertOptions(const Json& settings, const Json& params);
std::string rememberedTarget(std::string_view from);
bool rememberTarget(std::string_view from, std::string_view target);
void registerFileActions(ActionRegistry& registry);
void registerConvert(ActionRegistry& registry, ConversionGraph& graph);

struct ConvertProgress {
    std::optional<double> fraction;
    std::optional<double> secondsRemaining;
    bool operator==(const ConvertProgress&) const = default;
};

struct ConvertResult {
    std::filesystem::path output;
    std::string errorKey;
    std::string errorDetail;
    bool cancelled = false;
    std::string warningKey;
    std::string warningDetail;
    std::vector<std::filesystem::path> morePages;
    std::shared_ptr<const std::string> log;
};

ConvertResult convertFile(const std::filesystem::path& source, std::string_view target,
    const std::filesystem::path& ffmpeg, std::stop_token stop = {},
    const std::function<void(ConvertProgress)>& progress = {},
    const std::optional<std::filesystem::path>& folder = {});

struct FileJob {
    std::filesystem::path input;
    std::string from, to;
    std::filesystem::path output;
    std::stop_token stop;
    std::function<void(ConvertProgress)> progress;
};

using FileConverter = std::function<ConvertResult(const FileJob&)>;

void setFileConverter(FileConverter converter);

}
