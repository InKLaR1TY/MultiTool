#pragma once

#include <chrono>
#include <filesystem>
#include <stop_token>
#include <string>
#include <string_view>

namespace mt {

struct PageSetup {
    double widthMm = 210, heightMm = 297, topMm = 20, rightMm = 15, bottomMm = 20, leftMm = 20;
    bool backgrounds = true;
    std::filesystem::path resources;
};

inline constexpr std::string_view printResources = "https://source.multitool/";

struct PrintResult {
    std::string errorKey, detail;
    bool ok() const { return errorKey.empty(); }
};

PrintResult printToPdf(const std::filesystem::path& folder, const std::wstring& page, const std::filesystem::path& pdf,
    const PageSetup& setup, std::chrono::milliseconds patience, std::stop_token stop = {});

}
