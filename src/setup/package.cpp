#include "package.h"

#include "digest.h"
#include "shared/strings.h"

#include <algorithm>

namespace mt::setup {
namespace {

constexpr std::string_view manifestName = "manifest.json";
constexpr std::uint64_t manifestLimit = 16 << 20;

template<class Value>
Value need(formats::Result<Value> result) {
    if (!result) throw Failure{result.error().key, result.error().detail, result.cancelled()};
    if constexpr (!std::is_void_v<Value>) return std::move(*result);
}

}

Json fileListJson(const FileList& files) {
    Json::Array list;
    for (const auto& [name, file] : files) list.push_back(Json::Object{{"path", name}, {"size", file.size}, {"sha256", file.sha256}});
    return list;
}

bool safeName(std::string_view name) {
    if (name.empty() || name.size() > 1024 || name.front() == '/' || name.find_first_of("\\:*?\"<>|") != name.npos) return false;
    for (std::size_t start = 0; start <= name.size();) {
        const auto end = std::min(name.find('/', start), name.size());
        const auto part = name.substr(start, end - start);
        if (part.empty() || part == "." || part == ".." || part.back() == '.' || part.back() == ' ') return false;
        start = end + 1;
    }
    return true;
}

std::optional<FileList> readFileList(const Json& json) {
    if (!json.isArray()) return std::nullopt;
    FileList files;
    for (const auto& entry : json.asArray()) {
        const auto& name = entry["path"].asString();
        const auto size = entry["size"].asInt(-1);
        if (!safeName(name) || size < 0) return std::nullopt;
        files[name] = {static_cast<std::uint64_t>(size), entry["sha256"].asString()};
    }
    return files;
}

std::optional<Package> Package::open(const std::filesystem::path& file) {
    auto reader = formats::ZipReader::open(file);
    if (!reader) return std::nullopt;
    Package package(std::move(*reader), file);
    const auto text = package.read(manifestName);
    const auto manifest = text ? parseJson(*text) : std::nullopt;
    auto files = manifest ? readFileList((*manifest)["files"]) : std::nullopt;
    if (!files || (*manifest)["version"].asString().empty()) return std::nullopt;
    package.version_ = (*manifest)["version"].asString();
    std::erase_if(*files, [&](const auto& item) { return !package.reader_.find(item.first); });
    package.files_ = std::move(*files);
    return package;
}

std::optional<std::string> Package::read(std::string_view name) const {
    const auto bytes = reader_.read(name, manifestLimit);
    return bytes ? std::optional(std::string(formats::asText(*bytes))) : std::nullopt;
}

void Package::extract(std::string_view name, const std::filesystem::path& target, std::stop_token stop, const Bytes& progress) const {
    const auto* entry = reader_.find(name);
    const auto known = files_.find(name);
    if (!entry || known == files_.end()) throw Failure{"setup.error.package", std::string(name)};
    std::error_code error;
    std::filesystem::create_directories(target.parent_path(), error);
    if (error) throw Failure{"setup.error.write", error.message()};
    const auto source = need(reader_.openEntry(*entry, stop));
    const auto output = need(formats::OutputFile::create(target));
    Digest digest;
    std::vector<std::uint8_t> buffer(1 << 18);
    std::uint64_t total = 0;
    for (;;) {
        if (stop.stop_requested()) throw Failure{{}, {}, true};
        const auto count = need(source->read(buffer));
        if (!count) break;
        total += count;
        if (!digest.add({buffer.data(), count})) throw Failure{"setup.error.checksum", std::string(name)};
        need(output->write({buffer.data(), count}));
        if (progress) progress(count);
    }
    if (total != known->second.size || digest.finish() != known->second.sha256) throw Failure{"setup.error.checksum", std::string(name)};
    if (need(output->commit()).filename() != target.filename()) throw Failure{"setup.error.write", std::string(name)};
}

void Package::copyTo(const std::filesystem::path& target, const std::function<bool(std::string_view)>& wanted, std::stop_token stop) const {
    std::error_code error;
    std::filesystem::create_directories(target.parent_path(), error);
    const auto output = need(formats::OutputFile::create(target));
    formats::ZipWriter writer(*output);
    FileList kept;
    for (const auto& [name, file] : files_) {
        if (!wanted(name)) continue;
        need(writer.copy(reader_, *reader_.find(name), name, stop));
        kept[name] = file;
    }
    const auto manifest = dumpJson(Json::Object{{"version", version_}, {"files", fileListJson(kept)}});
    need(writer.add(manifestName, formats::asBytes(manifest)));
    need(writer.finish());
    need(output->commit());
}

void buildPackage(const std::filesystem::path& program, const std::filesystem::path& folder, std::string_view version,
    const std::filesystem::path& output, const Bytes& progress) {
    std::error_code error;
    std::filesystem::remove(output, error);
    std::filesystem::create_directories(output.parent_path(), error);
    const auto target = need(formats::OutputFile::create(output));
    const auto head = need(formats::InputFile::open(program));
    need(formats::copyAll(*head, *target));

    class Shifted final : public formats::SeekableSink {
    public:
        Shifted(formats::SeekableSink& inner, std::uint64_t start) : inner_(inner), start_(start) {}
        formats::Status write(formats::ByteView bytes) override { return inner_.write(bytes); }
        formats::Status patch(std::uint64_t offset, formats::ByteView bytes) override { return inner_.patch(start_ + offset, bytes); }

    private:
        formats::SeekableSink& inner_;
        std::uint64_t start_;
    } shifted(*target, head->size());

    formats::ZipWriter writer(shifted);
    FileList files;
    std::vector<std::filesystem::path> sources;
    for (const auto& entry : std::filesystem::recursive_directory_iterator(folder)) if (entry.is_regular_file()) sources.push_back(entry.path());
    std::ranges::sort(sources);
    for (const auto& source : sources) {
        const auto name = wideToUtf8(source.lexically_relative(folder).generic_wstring()).value_or("");
        if (!safeName(name)) throw Failure{"setup.error.package", name};
        need(writer.addFile(name, source));
        files[name] = {std::filesystem::file_size(source), fileDigest(source)};
        if (progress) progress(files[name].size);
    }
    const auto manifest = dumpJson(Json::Object{{"version", version}, {"files", fileListJson(files)}});
    need(writer.add(manifestName, formats::asBytes(manifest)));
    need(writer.finish());
    need(target->commit());
}

}
