#pragma once

#include "package.h"

namespace mt::setup {

std::string homeProblem(const std::filesystem::path& home, const std::filesystem::path& program);
std::vector<std::filesystem::path> copyTree(const std::filesystem::path& from, const std::filesystem::path& to,
    std::stop_token stop, const Bytes& progress = {}, const std::vector<std::wstring>& skipped = {});
void takeLegacy(const std::filesystem::path& roaming, const std::filesystem::path& local, const std::filesystem::path& data,
    const std::function<bool()>& accept, std::stop_token stop, const Bytes& progress = {});
void removeCopied(const std::filesystem::path& root, const std::vector<std::filesystem::path>& files);
std::uint64_t treeSize(const std::filesystem::path& folder);
void moveTree(const std::filesystem::path& from, const std::filesystem::path& to, const std::function<bool()>& accept,
    std::stop_token stop, const Bytes& progress = {});

void checkHome(const std::filesystem::path& home);
void useHome(const std::filesystem::path& home, std::stop_token stop, const Bytes& progress = {});
bool ownHome(const std::filesystem::path& home);
bool recycleHome(const std::filesystem::path& home);

}
