#pragma once

#include "io.h"

#include <functional>
#include <optional>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

namespace mt::formats {

struct ExtractLimits {
    std::uint64_t maxTotalBytes = std::uint64_t{64} << 30;
    std::uint64_t maxEntries = 1000000;
    std::uint64_t maxRatio = 200;
    std::uint64_t ratioAllowance = std::uint64_t{512} << 20;
};

struct SafeName {
    std::vector<std::wstring> parts;
    bool changed = false;
};

Result<SafeName> safeRelativeName(std::string_view utf8Name);
Status checkExtractLimits(const ExtractLimits& limits, std::uint64_t entries, std::uint64_t totalBytes, std::uint64_t packedBytes);

class SafeFolder {
public:
    static Result<std::unique_ptr<SafeFolder>> open(const std::filesystem::path& folder);
    ~SafeFolder();
    SafeFolder(const SafeFolder&) = delete;
    SafeFolder& operator=(const SafeFolder&) = delete;

    Result<std::filesystem::path> addDirectory(std::string_view utf8Name, std::stop_token stop = {});
    Result<std::filesystem::path> addFile(std::string_view utf8Name, ByteSource& content,
        std::optional<std::int64_t> modifiedUnix = std::nullopt, std::stop_token stop = {},
        const std::function<void(std::uint64_t)>& progress = {});
    void keep();

private:
    struct State;
    explicit SafeFolder(std::unique_ptr<State> state);
    std::unique_ptr<State> state_;
};

}
