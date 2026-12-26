#pragma once

#include "document.h"

#include <filesystem>
#include <stop_token>

namespace mt::documents {

struct ReadOptions {
    std::uint64_t maxXmlBytes = std::uint64_t{128} << 20;
    std::uint64_t maxPictureBytes = std::uint64_t{128} << 20;
    std::uint64_t maxPicturesBytes = std::uint64_t{1} << 30;
    std::stop_token stop;
};

Result<Document> readDocx(const std::filesystem::path& path, const ReadOptions& options = {});

}
