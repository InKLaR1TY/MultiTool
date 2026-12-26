#pragma once

#include "shared/temp_marker.h"
#include "convert.h"
#include "engines/engine_run.h"
#include <chrono>

namespace mt::convert {

using mt::EnginePriority;
using mt::ProcessResult;
using mt::runEngine;

inline constexpr std::chrono::milliseconds stallLimit = std::chrono::minutes(5);

std::vector<UINT> imageFrames(const std::filesystem::path& input);
HRESULT encodeImage(const std::filesystem::path& input, const std::filesystem::path& output,
    std::string_view target, std::stop_token stop, UINT frame = 0);


ConvertResult encodeMedia(const std::filesystem::path& ffmpeg, const std::filesystem::path& input,
    const std::filesystem::path& output, std::string_view from, std::string_view to, bool animated,
    std::stop_token stop, const std::function<void(ConvertProgress)>& progress);

class TempFile {
public:
    TempFile() = default;
    ~TempFile();
    TempFile(const TempFile&) = delete;
    TempFile& operator=(const TempFile&) = delete;
    bool create(const std::filesystem::path& directory, std::wstring_view extension, std::string& detail);
    const std::filesystem::path& path() const { return path_; }
    void release();

private:
    std::filesystem::path path_;
    TempMarker marker_;
};

}
