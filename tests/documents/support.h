#pragma once

#include "formats/zip.h"

#include <windows.h>

#include <filesystem>
#include <format>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "test.h"

namespace documents_test {

class Folder {
public:
    Folder() : path_(std::filesystem::temp_directory_path() / std::format(L"multitool-documents-{}-{}", GetCurrentProcessId(), ++count_)) {
        std::filesystem::create_directories(path_);
    }
    ~Folder() {
        std::error_code error;
        std::filesystem::remove_all(path_, error);
    }
    Folder(const Folder&) = delete;
    Folder& operator=(const Folder&) = delete;
    std::filesystem::path operator/(const wchar_t* name) const { return path_ / name; }

private:
    static inline int count_ = 0;
    std::filesystem::path path_;
};

inline void writeZip(const std::filesystem::path& path, const std::vector<std::pair<std::string, std::string>>& parts) {
    auto file = mt::formats::OutputFile::create(path);
    MT_CHECK(file);
    mt::formats::ZipWriter zip(**file);
    for (const auto& [name, text] : parts) MT_CHECK(zip.add(name, mt::formats::asBytes(text)));
    MT_CHECK(zip.finish());
    MT_CHECK((*file)->commit());
}

inline void save(const std::filesystem::path& path, std::string_view text) {
    auto file = mt::formats::OutputFile::create(path);
    MT_CHECK(file && (*file)->write(mt::formats::asBytes(text)) && (*file)->commit());
}

inline std::string readFile(const std::filesystem::path& path) {
    const auto bytes = mt::formats::readFileBytes(path, 1u << 30);
    MT_CHECK(bytes);
    return std::string(mt::formats::asText(*bytes));
}

}
