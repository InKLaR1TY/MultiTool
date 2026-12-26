#include <filesystem>
#include <fstream>
#include <iostream>
#include <string_view>

int wmain(int argc, wchar_t** argv) {
    if (argc == 2 && std::wstring_view(argv[1]) == L"-version") {
        std::cout << "Version: ImageMagick 7.1.2-38\n";
        return 0;
    }
    if (argc < 6) return 1;
    const bool ping = std::wstring_view(argv[1]) == L"identify";
    if (argc != (ping ? 6 : 12)) return 1;
    const std::wstring_view input = argv[ping ? 5 : 7];
    if (!input.starts_with(L"tga:") || !input.ends_with(L"[0]")) return 2;
    std::ifstream data(std::filesystem::path(input.substr(4, input.size() - 7)), std::ios::binary);
    if (!data.seekg(0, std::ios::end) || data.tellg() != std::streampos(18)) return 3;
    data.seekg(-1, std::ios::end);
    if (ping) {
        if (std::wstring_view(argv[2]) != L"-ping") return 4;
        std::cout << (data.get() == 'L' ? "10001 5000\n" : "32 16\n");
        return 0;
    }
    if (std::wstring_view(argv[8]) != L"-auto-orient" || data.get() != 'S') return 5;
    std::wstring_view output = argv[argc - 1];
    if (!output.starts_with(L"PNG32:")) return 6;
    std::error_code error;
    std::filesystem::copy_file(std::filesystem::path(argv[0]).parent_path() / L"decoded.png",
        std::filesystem::path(output.substr(6)), error);
    return error ? 7 : 0;
}
