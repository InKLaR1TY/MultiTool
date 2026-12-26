#pragma once

#include "formats/zip.h"
#include "shared/json.h"

#include <filesystem>
#include <functional>
#include <map>

namespace mt::setup {

struct Failure {
    std::string key, detail;
    bool cancelled = false;
};

struct PackedFile {
    std::uint64_t size = 0;
    std::string sha256;
    bool operator==(const PackedFile&) const = default;
};

using FileList = std::map<std::string, PackedFile, std::less<>>;
using Bytes = std::function<void(std::uint64_t)>;

Json fileListJson(const FileList& files);
std::optional<FileList> readFileList(const Json& json);
bool safeName(std::string_view name);

class Package {
public:
    static std::optional<Package> open(const std::filesystem::path& file);

    const std::string& version() const { return version_; }
    const FileList& files() const { return files_; }
    const std::filesystem::path& path() const { return path_; }
    std::optional<std::string> read(std::string_view name) const;
    void extract(std::string_view name, const std::filesystem::path& target, std::stop_token stop, const Bytes& progress = {}) const;
    void copyTo(const std::filesystem::path& target, const std::function<bool(std::string_view)>& wanted, std::stop_token stop) const;

private:
    Package(formats::ZipReader reader, std::filesystem::path path) : reader_(std::move(reader)), path_(std::move(path)) {}

    formats::ZipReader reader_;
    std::filesystem::path path_;
    std::string version_;
    FileList files_;
};

void buildPackage(const std::filesystem::path& program, const std::filesystem::path& folder, std::string_view version,
    const std::filesystem::path& output, const Bytes& progress = {});

}
