#pragma once

#include "convert.h"
#include "read.h"

#include <string_view>

namespace mt::documents {

Result<Document> readHtml(const std::filesystem::path& path, const ReadOptions& options = {});
Result<Document> readHtml(std::string_view utf8, const ReadOptions& options = {});
Result<Document> readMarkdown(const std::filesystem::path& path, const ReadOptions& options = {});
Result<Document> readText(const std::filesystem::path& path, const ReadOptions& options = {});
Result<Converted> writeDocx(const Document& document, const std::filesystem::path& path, std::stop_token stop = {});

}
