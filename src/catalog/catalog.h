#pragma once

#include "graph/graph.h"
#include "shared/actions.h"

#include <filesystem>
#include <string>

namespace mt {

void registerAll(ActionRegistry& registry, ConversionGraph& graph);
Json catalogJson(const ActionRegistry& registry, const ConversionGraph& graph);
std::string catalogText();
bool writeCatalog(const std::filesystem::path& file, std::string* error = nullptr);

}
