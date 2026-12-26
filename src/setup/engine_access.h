#pragma once

#include "install.h"
#include "engines/engines.h"

namespace mt::setup {

const EngineInfo* optionalEngine(std::string_view id, const ModuleCatalog& catalog);
Json optionalEngineState(const EngineInfo& info);
std::filesystem::path engineSetupProgram();
Json changeOptionalEngine(std::string_view id, bool remove, std::stop_token stop, const std::function<void(Json)>& progress);

}
