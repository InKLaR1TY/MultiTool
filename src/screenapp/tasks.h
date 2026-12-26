#pragma once

#include "shared/settings.h"

#include <windows.h>

#include <filesystem>
#include <string>

namespace mt::screenapp {

struct Job {
    std::string action, format;
    int delay = -1;
    DWORD after = 0;
};

bool stopRecording();
void record(const Settings& settings, RECT area, std::string_view format, const std::filesystem::path& ffmpeg);
void scrollCapture(const Settings& settings, RECT area);
std::filesystem::path outputFile(const Settings& settings, bool video, std::string_view extension);
std::filesystem::path ffmpegPath(const Settings& settings);
int perform(const Settings& settings, const Job& job);

}
