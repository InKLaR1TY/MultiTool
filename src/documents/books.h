#pragma once

#include "convert.h"
#include "read.h"

namespace mt::documents {

Result<Document> readFb2(const std::filesystem::path& path, const ReadOptions& options = {});
Result<Document> readEpub(const std::filesystem::path& path, const ReadOptions& options = {});
Result<Converted> writeFb2(Document document, const std::filesystem::path& path, const ConvertOptions& options = {});
Result<Converted> writeEpub(Document document, const std::filesystem::path& path, const ConvertOptions& options = {});

}
