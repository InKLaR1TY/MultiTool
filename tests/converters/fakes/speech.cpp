#include <windows.h>

#include <filesystem>
#include <fstream>
#include <iostream>
#include <string_view>

int wmain(int argc, wchar_t** argv) {
    const auto arg = [&](std::wstring_view key) -> std::wstring_view {
        for (int i = 1; i < argc; ++i) if (argv[i] == key) return i + 1 < argc ? argv[i + 1] : L"present";
        return {};
    };
    if (!arg(L"-version").empty()) {
        std::cout << "ffmpeg version 1.0\n";
        return 0;
    }
    if (const auto input = arg(L"-i"); !input.empty()) {
        const std::filesystem::path path(input);
        if (!std::filesystem::is_regular_file(path) || arg(L"-map") != L"0:a:0" || arg(L"-ar") != L"16000" ||
            arg(L"-ac") != L"1" || arg(L"-c:a") != L"pcm_s16le") return 5;
        if (path.filename() == L"silent.mp4") {
            std::cerr << "Stream map '0:a:0' matches no streams.\n";
            return 1;
        }
        std::ofstream("audio.wav") << (path.filename() == L"failed.mp4" ? "bad" : "good");
        return 0;
    }
    const auto model = arg(L"-m");
    for (auto ch : model) if (ch > 127) return 6;
    if (!std::filesystem::is_regular_file(std::filesystem::path(model)) || arg(L"-f") != L"audio.wav" ||
        arg(L"-of") != L"transcript" || arg(L"-pp").empty()) return 7;
    std::string wave;
    std::ifstream("audio.wav") >> wave;
    if (wave != "good") return 8;
    const auto* type = !arg(L"-otxt").empty() ? ".txt" : !arg(L"-osrt").empty() ? ".srt" : !arg(L"-ovtt").empty() ? ".vtt" : "";
    if (!*type) return 9;
    std::cout << "garbage\nwhisper_print_progress_callback: progress =  42%\n" << std::flush;
    if (arg(L"-l") == L"en") Sleep(5000);
    std::ofstream(std::string("transcript") + type, std::ios::binary) << "Привет\n";
    return 0;
}
