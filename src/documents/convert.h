#pragma once

#include "document.h"

#include <chrono>
#include <filesystem>
#include <stop_token>

namespace mt::documents {

struct ConvertOptions {
    std::chrono::milliseconds patience = std::chrono::minutes(5);
    std::stop_token stop;
};

struct Converted {
    std::filesystem::path output;
    std::vector<Notice> notices;
};

Result<Document> readDocument(const std::filesystem::path& input, std::stop_token stop = {});
Result<Converted> writeDocument(Document document, const std::filesystem::path& output, const ConvertOptions& options = {});
Result<Converted> convertDocument(const std::filesystem::path& input, const std::filesystem::path& output, const ConvertOptions& options = {});

}
