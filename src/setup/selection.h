#pragma once

#include "package.h"
#include "shared/modules.h"

namespace mt::setup {

ModuleSelection neededEngines(const ModuleCatalog& catalog, const ModuleSelection& selected);
bool fileNeeded(const ModuleCatalog& catalog, const ModuleSelection& selected, std::string_view name);
std::uint64_t selectionSize(const ModuleCatalog& catalog, const ModuleSelection& selected, const FileList& files);
std::uint64_t moduleSize(const ModuleCatalog& catalog, const ModuleItem& item, const FileList& files);
std::optional<ModuleSelection> parseSelection(const ModuleCatalog& catalog, std::string_view names);

}
