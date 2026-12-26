#pragma once

#include "package.h"

#include "engines/engines.h"

namespace mt::setup {

struct Download {
    std::string url, sha256;
    std::uint64_t size = 0;
};

void fetch(const Download& download, const std::filesystem::path& target, std::stop_token stop, const Bytes& progress = {});
std::filesystem::path unpackEngine(const EngineInfo& info, const std::filesystem::path& archive, const std::filesystem::path& folder,
    const std::filesystem::path& sevenZip, std::stop_token stop);
std::uint64_t engineDownloadSize(const std::string& id, bool sevenZipReady);
void fetchEngine(const EngineInfo& info, const std::filesystem::path& folder, const std::filesystem::path& work,
    const std::filesystem::path& sevenZip, std::stop_token stop, const Bytes& progress = {});

}
