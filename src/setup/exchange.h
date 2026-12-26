#pragma once

#include "package.h"

namespace mt::setup {

std::filesystem::path under(const std::filesystem::path& folder, std::string_view name);

class Exchange {
public:
    explicit Exchange(std::filesystem::path folder);

    std::filesystem::path staged(std::string_view name) const;
    void commit(const std::vector<std::string>& added, const std::vector<std::string>& removed);
    void discard();

    static bool unfinished(const std::filesystem::path& folder);
    static void recover(const std::filesystem::path& folder);
    static void cleanOld(const std::filesystem::path& folder);

    std::function<void(std::size_t)> onStep;

private:
    std::filesystem::path folder_, work_;
};

bool flushFile(const std::filesystem::path& file);
void removeEmptyFolders(const std::filesystem::path& folder, const std::vector<std::string>& names);

}
