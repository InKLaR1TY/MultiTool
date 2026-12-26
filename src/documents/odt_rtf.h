#pragma once

#include "convert.h"
#include "read.h"

namespace mt::documents {

Result<Document> readOdt(const std::filesystem::path& input, const ReadOptions& options = {});
Result<Document> readRtf(const std::filesystem::path& input, const ReadOptions& options = {});
Result<Converted> writeOdt(const Document& document, const std::filesystem::path& output, const ConvertOptions& options = {});
Result<Converted> writeRtf(const Document& document, const std::filesystem::path& output, const ConvertOptions& options = {});

}
