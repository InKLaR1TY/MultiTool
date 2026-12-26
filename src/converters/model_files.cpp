#include "parts.h"

#include "formats/io.h"
#include "models/models.h"

#include <fstream>
#include <ostream>
#include <sstream>
#include <streambuf>
#include <vector>

namespace mt::converters {
namespace {

models::Format modelFormat(std::string_view id, bool writing) {
    if (id == "stl") return writing ? models::Format::stlBinary : models::Format::stl;
    if (id == "ply") return writing ? models::Format::plyLittleEndian : models::Format::ply;
    if (id == "obj") return models::Format::obj;
    if (id == "3mf") return models::Format::threeMf;
    return id == "glb" ? models::Format::glb : models::Format::gltf;
}

class FileBuffer final : public std::streambuf {
public:
    explicit FileBuffer(formats::OutputFile& file) : file_(file), buffer_(1 << 16) {
        setp(buffer_.data(), buffer_.data() + buffer_.size());
    }

protected:
    int_type overflow(int_type letter) override {
        if (sync() != 0) return traits_type::eof();
        if (!traits_type::eq_int_type(letter, traits_type::eof())) sputc(traits_type::to_char_type(letter));
        return traits_type::not_eof(letter);
    }

    int sync() override {
        const std::string_view ready(pbase(), static_cast<std::size_t>(pptr() - pbase()));
        const auto written = file_.write(formats::asBytes(ready));
        setp(buffer_.data(), buffer_.data() + buffer_.size());
        return written ? 0 : -1;
    }

private:
    formats::OutputFile& file_;
    std::vector<char> buffer_;
};

}

ConvertResult convertModel(const FileJob& job) {
    std::ifstream input(job.input, std::ios::binary);
    if (!input) return failed("error.convert.input");
    auto read = models::readMesh(modelFormat(job.from, false), input, {job.input.parent_path(), job.stop});
    if (!read.status) return failed(read.status.errorKey);

    ConvertResult result;
    std::string materialName;
    models::WriteOptions options;
    options.stop = job.stop;
    std::ostringstream materials;
    if (job.to == "obj" && !read.mesh.materials.empty()) {
        materialName = "materials.mtl";
        options.objMaterials = &materials;
        std::ostringstream trial;
        options.objMaterialFile = materialName;
        models::Mesh palette;
        palette.vertices.resize(3);
        palette.vertices[1].position = {1, 0, 0};
        palette.vertices[2].position = {0, 1, 0};
        palette.triangles.push_back({{0, 1, 2}, {}, 0u});
        palette.materials = read.mesh.materials;
        if (const auto done = models::writeMesh(models::Format::obj, palette, trial, options); !done) return failed(done.errorKey);
        auto materialPath = job.output;
        auto saved = saveBytes(materialPath.replace_extension(L".mtl"), materials.str());
        if (!saved.errorKey.empty()) return saved;
        result.morePages.push_back(saved.output);
        const auto name = saved.output.filename().u8string();
        materialName.assign(name.begin(), name.end());
        options.objMaterialFile = materialName;
        materials.str({});
    }

    const auto discard = [&](ConvertResult failure) {
        std::error_code error;
        for (const auto& file : result.morePages) std::filesystem::remove(file, error);
        return failure;
    };
    auto file = formats::OutputFile::create(job.output);
    if (!file) return discard(failed(file.error().key, file.error().detail));
    FileBuffer buffer(**file);
    std::ostream output(&buffer);
    const auto written = models::writeMesh(modelFormat(job.to, true), read.mesh, output, options);
    if (!written) return discard(failed(written.errorKey));
    output.flush();
    if (!output) return discard(failed("error.convert.output"));
    auto saved = (*file)->commit();
    if (!saved) return discard(failed(saved.error().key, saved.error().detail));
    result.output = std::move(*saved);
    if (!read.status.notices.empty()) result.warningKey = read.status.notices.front();
    else if (!written.notices.empty()) result.warningKey = written.notices.front();
    return result;
}

}
