#pragma once

#include "read.h"

namespace mt::documents {

Result<Document> readDoc(const std::filesystem::path& path, const ReadOptions& options = {});
Result<Document> readPpt(const std::filesystem::path& path, const ReadOptions& options = {});

}
