#include <windows.h>

#include <filesystem>
#include <fstream>
#include <iostream>
#include <string_view>

int wmain(int argc, wchar_t** argv) {
    if (argc > 1 && std::wstring_view(argv[argc - 1]) == L"-version") {
        std::cout << "ffmpeg version 1.0\n";
        return 0;
    }
    if (argc == 2 && std::wstring_view(argv[1]) == L"hold") {
        const HANDLE part = CreateFileW(L"child.part", GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (part == INVALID_HANDLE_VALUE) return 10;
        std::ofstream("child.ready") << "ready";
        Sleep(15000);
        CloseHandle(part);
        return 0;
    }
    const auto has = [&](std::wstring_view key) {
        for (int i = 1; i < argc - 2; ++i) if (argv[i] == key) return true;
        return false;
    };
    for (const auto* key : {L"--ignore-config", L"--no-exec", L"--no-playlist", L"--no-cookies-from-browser", L"--windows-filenames", L"--no-warnings", L"--newline"})
        if (!has(key)) return 11;
    if (argc < 3 || std::wstring_view(argv[argc - 2]) != L"--") return 12;
    const std::wstring_view url(argv[argc - 1]);
    if (!url.starts_with(L"https://example.invalid/")) return 13;
    if (has(L"--dump-single-json")) {
        if (url.ends_with(L"/private")) { std::cerr << "ERROR: Private video\n"; return 1; }
        if (url.ends_with(L"/signin")) { std::cerr << "ERROR: Sign in to continue\n"; return 1; }
        if (url.ends_with(L"/unsupported")) { std::cerr << "ERROR: Unsupported URL\n"; return 1; }
        if (url.ends_with(L"/offline")) { std::cerr << "ERROR: Connection refused\n"; return 1; }
        if (url.ends_with(L"/garbage")) std::cout << "garbage\n";
        else if (url.ends_with(L"/list")) std::cout << R"({"title":"List","_type":"playlist","entries":[]})" << '\n';
        else std::cout << R"({"title":"Моё видео","uploader":"Автор","duration":42.5,"filesize_approx":8000,"formats":[{"height":720},{"height":1080},{"height":720}]})" << '\n';
        return 0;
    }
    if (!has(L"--progress-template") || !has(L"--ffmpeg-location")) return 14;
    std::ofstream("video.part") << "partial";
    if (url.ends_with(L"/fail")) return 6;
    if (url.ends_with(L"/full")) { std::cerr << "ERROR: No space left on device\n"; return 1; }
    if (url.ends_with(L"/cancel")) {
        STARTUPINFOW start{};
        start.cb = sizeof(start);
        PROCESS_INFORMATION child{};
        auto command = L"\"" + std::wstring(argv[0]) + L"\" hold";
        if (!CreateProcessW(argv[0], command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &start, &child)) return 15;
        CloseHandle(child.hProcess);
        CloseHandle(child.hThread);
        for (int i = 0; i < 200 && !std::filesystem::exists("child.ready"); ++i) Sleep(10);
        if (!std::filesystem::exists("child.ready")) return 16;
    }
    std::cout << "garbage\nMT_PROGRESS:{\"downloaded_bytes\":40,\"total_bytes\":100}\n" << std::flush;
    if (url.ends_with(L"/cancel")) Sleep(10000);
    const bool audio = has(L"--audio-format");
    const std::filesystem::path file(audio ? L"Моё видео [id].mp3" : L"Моё видео [id].mp4");
    std::ofstream(file) << "complete";
    if (has(L"--write-subs")) std::ofstream(std::filesystem::path(L"Моё видео [id].ru.vtt")) << "WEBVTT";
    if (url.ends_with(L"/escape")) std::cout << R"(MT_PATH:"../outside.mp4")" << '\n';
    else std::cout << (audio ? R"(MT_PATH:"Моё видео [id].mp3")" : R"(MT_PATH:"Моё видео [id].mp4")") << '\n';
    return 0;
}
