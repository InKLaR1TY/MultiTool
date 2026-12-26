#include "formats/zip.h"
#include "models/models.h"
#include "test.h"

#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <fstream>
#include <sstream>

namespace {

using namespace mt::models;

ReadResult read(Format format, std::string_view data, const ReadOptions& options = {}) {
    std::istringstream input{std::string(data)};
    return readMesh(format, input, options);
}

bool has(const Status& status, std::string_view key) {
    return std::ranges::find(status.notices, key) != status.notices.end();
}

Mesh sample() {
    Mesh mesh;
    mesh.vertices.resize(3);
    mesh.vertices[0].position = {0, 0, 0};
    mesh.vertices[1].position = {1, 0, 0};
    mesh.vertices[2].position = {0, 1, 0};
    for (auto& vertex : mesh.vertices) vertex.normal = Vec3{0, 0, 1};
    mesh.vertices[0].texcoord = Vec2{0.25, 0.75};
    mesh.vertices[0].color = Color{1, 0, 0, 1};
    mesh.groups = {"Крыло"};
    mesh.materials = {{"Рубин", {0.5, 0.25, 0, 0.5}}};
    mesh.triangles = {{{0, 1, 2}, 0, 0}};
    mesh.unit = Unit::meter;
    mesh.upAxis = UpAxis::y;
    return mesh;
}

std::string write(Format format, const Mesh& mesh) {
    std::ostringstream stream;
    MT_CHECK(writeMesh(format, mesh, stream));
    return stream.str();
}

class FixtureDirectory {
public:
    FixtureDirectory() {
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        path = std::filesystem::current_path() / ("mt-models-test-" + std::to_string(stamp));
        MT_CHECK(std::filesystem::create_directory(path));
    }

    ~FixtureDirectory() {
        std::error_code error;
        for (auto file = files.rbegin(); file != files.rend(); ++file) std::filesystem::remove(*file, error);
        std::filesystem::remove(path, error);
    }

    void put(const std::filesystem::path& relative, std::string_view data) {
        const auto file = path / relative;
        if (file.parent_path() != path && std::filesystem::create_directory(file.parent_path())) {
            files.push_back(file.parent_path());
        }
        files.push_back(file);
        std::ofstream output(file, std::ios::binary);
        output.write(data.data(), static_cast<std::streamsize>(data.size()));
        MT_CHECK(output.good());
    }

    std::filesystem::path path;

private:
    std::vector<std::filesystem::path> files;
};

void appendFloat(std::string& value, float component) {
    auto bits = std::bit_cast<std::uint32_t>(component);
    for (int i = 0; i < 4; ++i) {
        value += static_cast<char>(bits & 255);
        bits >>= 8;
    }
}

std::string trianglePositions() {
    std::string data;
    for (float number : {0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 1.f, 0.f}) appendFloat(data, number);
    return data;
}

std::string sideGltf(std::string_view uri, std::string_view nodes =
                    R"("nodes":[{"mesh":0}],"scenes":[{"nodes":[0]}],"scene":0)") {
    return std::string(R"({"asset":{"version":"2.0"},"buffers":[{"byteLength":36,"uri":")") + std::string(uri) +
        R"("}],"bufferViews":[{"buffer":0,"byteLength":36}],"accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3"}],"meshes":[{"primitives":[{"attributes":{"POSITION":0}}]}],)" +
        std::string(nodes) + "}";
}

MT_TEST(stl_round_trips_both_encodings_and_solid_binary_header) {
    const auto mesh = sample();
    for (const auto format : {Format::stlText, Format::stlBinary}) {
        auto data = write(format, mesh);
        if (format == Format::stlBinary) data.replace(0, 5, "solid");
        const auto result = read(Format::stl, data);
        MT_CHECK(result.status);
        MT_EQ(result.mesh.vertices.size(), 3u);
        MT_EQ(result.mesh.triangles.size(), 1u);
        MT_EQ(result.mesh.vertices[1].position, mesh.vertices[1].position);
        MT_EQ(result.mesh.vertices[0].normal, mesh.vertices[0].normal);
        MT_EQ(result.mesh.unit, Unit::unknown);
        if (format == Format::stlText) {
            MT_EQ(result.mesh.groups, mesh.groups);
            MT_EQ(result.mesh.triangles[0].group, 0u);
        }
    }
}

MT_TEST(stl_reports_loss_and_checks_binary_count) {
    auto mesh = sample();
    mesh.vertices[1].normal = Vec3{1, 0, 0};
    std::ostringstream output;
    const auto status = writeMesh(Format::stl, mesh, output);
    MT_CHECK(status);
    MT_CHECK(has(status, "notice.models.materials_lost"));
    MT_CHECK(has(status, "notice.models.groups_lost"));
    MT_CHECK(has(status, "notice.models.metadata_lost"));
    MT_CHECK(has(status, "notice.models.normals_changed"));
    auto data = output.str();
    data.pop_back();
    MT_EQ(read(Format::stl, data).status.errorKey, "error.models.invalid");
    data.replace(80, 4, 4, static_cast<char>(255));
    MT_EQ(read(Format::stlBinary, data).status.errorKey, "error.models.limit");
}

MT_TEST(obj_triangulates_concave_polygon_with_negative_indices) {
    const auto result = read(Format::obj,
        "v 0 0 0\nv 2 0 0\nv 2 2 0\nv 1 1 0\nv 0 2 0\n"
        "vt 0.25 0.75\nvn 0 0 1\ng Конёк\nf -5/1/1 -4/1/1 -3/1/1 -2/1/1 -1/1/1\n");
    MT_CHECK(result.status);
    MT_EQ(result.mesh.triangles.size(), 3u);
    MT_EQ(result.mesh.groups[0], "Конёк");
    MT_EQ(result.mesh.vertices[0].texcoord, (Vec2{0.25, 0.25}));
    double area = 0;
    for (const auto& face : result.mesh.triangles) {
        const auto a = result.mesh.vertices[face.vertices[0]].position;
        const auto b = result.mesh.vertices[face.vertices[1]].position;
        const auto c = result.mesh.vertices[face.vertices[2]].position;
        const auto sum = (b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0]);
        MT_CHECK(sum > 0);
        area += sum / 2;
    }
    MT_EQ(area, 3);
}

MT_TEST(obj_rejects_bad_index_and_self_intersection) {
    const std::string head = "v 0 0 0\nv 1 1 0\nv 0 1 0\nv 1 0 0\n";
    MT_EQ(read(Format::obj, head + "f 1 2 5\n").status.errorKey, "error.models.invalid");
    MT_EQ(read(Format::obj, head + "f 1 2 3 4\n").status.errorKey, "error.models.invalid");
    std::string oversized = head + "f";
    for (int i = 0; i < 129; ++i) oversized += " 1";
    MT_EQ(read(Format::obj, oversized).status.errorKey, "error.models.limit");
}

MT_TEST(obj_material_stream_and_local_unicode_material_file) {
    FixtureDirectory fixture;
    const auto mesh = sample();
    std::ostringstream output;
    std::ostringstream mtl;
    const auto status = writeMesh(Format::obj, mesh, output, {&mtl, "цвет крыла.mtl", {}});
    MT_CHECK(status);
    fixture.put(L"цвет крыла.mtl", mtl.str());
    const auto result = read(Format::obj, output.str(), {fixture.path, {}});
    MT_CHECK(result.status);
    MT_EQ(result.mesh.groups, mesh.groups);
    MT_EQ(result.mesh.materials[0].baseColor, mesh.materials[0].baseColor);
    MT_EQ(result.mesh.materials[0].name, mesh.materials[0].name);
    MT_EQ(result.mesh.triangles[0].material, 0u);
    MT_EQ(result.mesh.vertices[0].texcoord, mesh.vertices[0].texcoord);
    MT_EQ(result.mesh.vertices[0].color, mesh.vertices[0].color);
    MT_EQ(result.mesh.unit, mesh.unit);
    MT_EQ(result.mesh.upAxis, mesh.upAxis);
    std::ostringstream missingMtl;
    MT_CHECK(has(writeMesh(Format::obj, mesh, missingMtl), "notice.models.materials_lost"));
    const auto missingFile = read(Format::obj, output.str());
    MT_CHECK(missingFile.status);
    MT_CHECK(has(missingFile.status, "notice.models.material_missing"));
    const auto traversal = read(Format::obj, "mtllib ../escape.mtl\n");
    MT_EQ(traversal.status.errorKey, "error.models.reference");
}

MT_TEST(ply_round_trips_all_encodings_and_optional_attributes) {
    const auto mesh = sample();
    for (const auto format : {Format::plyText, Format::plyLittleEndian, Format::plyBigEndian}) {
        std::ostringstream output;
        const auto status = writeMesh(format, mesh, output);
        MT_CHECK(status);
        MT_CHECK(has(status, "notice.models.materials_lost"));
        const auto result = read(Format::ply, output.str());
        MT_CHECK(result.status);
        MT_EQ(result.mesh.vertices[1].position, mesh.vertices[1].position);
        MT_EQ(result.mesh.vertices[0].normal, mesh.vertices[0].normal);
        MT_EQ(result.mesh.vertices[0].color, mesh.vertices[0].color);
        MT_EQ(result.mesh.vertices[0].texcoord, mesh.vertices[0].texcoord);
        MT_CHECK(!result.mesh.vertices[1].color);
        MT_CHECK(!result.mesh.vertices[1].texcoord);
        MT_EQ(result.mesh.triangles[0].vertices, mesh.triangles[0].vertices);
        MT_EQ(result.mesh.unit, mesh.unit);
        MT_EQ(result.mesh.upAxis, mesh.upAxis);
    }
}

MT_TEST(ply_reads_face_before_vertices_and_rejects_truncation) {
    const std::string data =
        "ply\r\nformat ascii 1.0\r\nelement face 1\r\nproperty list uchar int vertex_index\r\n"
        "element vertex 4\r\nproperty float y\r\nproperty float x\r\nproperty float z\r\nend_header\r\n"
        "4 0 1 2 3\r\n0 0 0\r\n0 1 0\r\n1 1 0\r\n1 0 0\r\n";
    const auto result = read(Format::plyText, data);
    MT_CHECK(result.status);
    MT_EQ(result.mesh.triangles.size(), 2u);
    auto binary = write(Format::plyBigEndian, sample());
    binary.pop_back();
    MT_EQ(read(Format::ply, binary).status.errorKey, "error.models.invalid");
}

MT_TEST(ply_retains_per_corner_uv_seams) {
    const auto result = read(Format::ply,
        "ply\nformat ascii 1.0\nelement vertex 4\nproperty float x\nproperty float y\nproperty float z\n"
        "element face 2\nproperty list uchar float texcoord\nproperty list uchar int vertex_indices\nend_header\n"
        "0 0 0\n1 0 0\n1 1 0\n0 1 0\n"
        "6 0 0 1 0 1 1 3 0 1 2\n6 0.25 0 1 1 0 1 3 0 2 3\n");
    MT_CHECK(result.status);
    MT_EQ(result.mesh.vertices.size(), 5u);
    const auto first = result.mesh.triangles[0].vertices[0];
    const auto second = result.mesh.triangles[1].vertices[0];
    MT_CHECK(first != second);
    MT_EQ(result.mesh.vertices[first].position, result.mesh.vertices[second].position);
    MT_EQ(result.mesh.vertices[first].texcoord, (Vec2{0, 0}));
    MT_EQ(result.mesh.vertices[second].texcoord, (Vec2{0.25, 0}));
}

MT_TEST(gltf_and_glb_round_trip_geometry_material_and_groups) {
    auto mesh = sample();
    mesh.triangles.push_back({{2, 1, 0}, {}, {}});
    for (const auto format : {Format::gltf, Format::glb}) {
        const auto result = read(format, write(format, mesh));
        MT_CHECK(result.status);
        MT_EQ(result.mesh.unit, Unit::meter);
        MT_EQ(result.mesh.upAxis, UpAxis::y);
        MT_EQ(result.mesh.vertices.size(), 3u);
        MT_EQ(result.mesh.triangles.size(), 2u);
        MT_EQ(result.mesh.vertices[1].position, mesh.vertices[1].position);
        MT_EQ(result.mesh.vertices[0].normal, mesh.vertices[0].normal);
        MT_EQ(result.mesh.vertices[0].texcoord, mesh.vertices[0].texcoord);
        MT_CHECK(!result.mesh.vertices[1].texcoord);
        MT_EQ(result.mesh.vertices[0].color, mesh.vertices[0].color);
        MT_EQ(result.mesh.materials[0].baseColor, mesh.materials[0].baseColor);
        MT_EQ(result.mesh.triangles[0].group, 0u);
        MT_EQ(result.mesh.triangles[0].material, 0u);
        MT_CHECK(!result.mesh.triangles[1].group);
        MT_EQ(result.mesh.groups, mesh.groups);
    }
}

MT_TEST(gltf_exports_meter_y_up_and_notices_unknown_input) {
    auto mesh = sample();
    mesh.unit = Unit::millimeter;
    mesh.upAxis = UpAxis::z;
    mesh.vertices[1].position = {0, 1000, 2000};
    const auto result = read(Format::glb, write(Format::glb, mesh));
    MT_CHECK(result.status);
    MT_EQ(result.mesh.vertices[1].position, (Vec3{0, 2, -1}));
    MT_EQ(result.mesh.vertices[1].normal, (Vec3{0, 1, 0}));
    mesh.unit = Unit::unknown;
    std::ostringstream output;
    MT_CHECK(has(writeMesh(Format::gltf, mesh, output), "notice.models.metadata_assumed"));
}

MT_TEST(gltf_reads_local_side_buffer_and_applies_hierarchy_and_mirroring) {
    FixtureDirectory fixture;
    fixture.put(L"данные/mesh %.bin", trianglePositions());
    const auto input = sideGltf("данные/mesh%20%25.bin",
        R"("nodes":[{"translation":[10,2,0],"children":[1]},{"name":"Mirror","mesh":0,"scale":[-2,1,1],"translation":[0,3,0]}],"scenes":[{"nodes":[0]}],"scene":0)");
    const auto result = read(Format::gltf, input, {fixture.path, {}});
    MT_CHECK(result.status);
    MT_EQ(result.mesh.vertices[0].position, (Vec3{10, 5, 0}));
    MT_EQ(result.mesh.vertices[1].position, (Vec3{8, 5, 0}));
    MT_EQ(result.mesh.triangles[0].vertices, (std::array<std::uint32_t, 3>{0, 2, 1}));
    MT_EQ(result.mesh.groups[0], "Mirror");
}

MT_TEST(gltf_blocks_unsafe_references_and_cycles) {
    FixtureDirectory fixture;
    fixture.put("mesh.bin", trianglePositions());
    for (const auto uri : {"../mesh.bin", "%2e%2e/mesh.bin", "http://host/a", "//host/a", "/mesh.bin",
                            "folder%2Fmesh.bin", "folder%5Cmesh.bin", "mesh.bin%3Astream", "NUL.bin"}) {
        const auto result = read(Format::gltf, sideGltf(uri), {fixture.path, {}});
        MT_EQ(result.status.errorKey, "error.models.reference");
        MT_CHECK(result.mesh.vertices.empty());
    }
    const auto cycle = sideGltf("mesh.bin", R"("nodes":[{"mesh":0,"children":[1]},{"children":[0]}])");
    MT_EQ(read(Format::gltf, cycle, {fixture.path, {}}).status.errorKey, "error.models.invalid");
}

MT_TEST(gltf_checks_glb_length_and_accessor_bounds) {
    auto data = write(Format::glb, sample());
    data.pop_back();
    MT_EQ(read(Format::glb, data).status.errorKey, "error.models.invalid");
    FixtureDirectory fixture;
    fixture.put("mesh.bin", trianglePositions());
    auto bad = sideGltf("mesh.bin");
    bad.replace(bad.find("\"count\":3"), 9, "\"count\":4");
    MT_EQ(read(Format::gltf, bad, {fixture.path, {}}).status.errorKey, "error.models.invalid");
}

MT_TEST(gltf_sparse_positions_and_normalized_colors) {
    FixtureDirectory fixture;
    std::string data{"\1\2\0\0", 4};
    for (float number : {1.f, 0.f, 0.f, 0.f, 1.f, 0.f}) appendFloat(data, number);
    for (int i = 0; i < 3; ++i) {
        for (std::uint8_t component : {std::uint8_t{255}, std::uint8_t{128}, std::uint8_t{0}, std::uint8_t{255}}) {
            data += static_cast<char>(component);
        }
    }
    fixture.put("mesh.bin", data);
    const auto result = read(Format::gltf,
        R"({"asset":{"version":"2.0"},"buffers":[{"uri":"mesh.bin","byteLength":40}],)"
        R"("bufferViews":[{"buffer":0,"byteLength":2},{"buffer":0,"byteOffset":4,"byteLength":24},{"buffer":0,"byteOffset":28,"byteLength":12}],)"
        R"("accessors":[{"componentType":5126,"count":3,"type":"VEC3","sparse":{"count":2,"indices":{"bufferView":0,"componentType":5121},"values":{"bufferView":1}}},)"
        R"({"bufferView":2,"componentType":5121,"count":3,"type":"VEC4","normalized":true}],)"
        R"("meshes":[{"primitives":[{"attributes":{"POSITION":0,"COLOR_0":1}}]}]})",
        {fixture.path, {}});
    MT_CHECK(result.status);
    MT_EQ(result.mesh.vertices[0].position, (Vec3{0, 0, 0}));
    MT_EQ(result.mesh.vertices[1].position, (Vec3{1, 0, 0}));
    MT_EQ(result.mesh.vertices[2].position, (Vec3{0, 1, 0}));
    MT_EQ(result.mesh.vertices[0].color, (Color{1, 128.0 / 255, 0, 1}));
}

MT_TEST(gltf_nodes_transform_normals_by_inverse_transpose) {
    FixtureDirectory fixture;
    auto data = trianglePositions();
    for (int i = 0; i < 3; ++i) {
        appendFloat(data, 1);
        appendFloat(data, 1);
        appendFloat(data, 0);
    }
    fixture.put("mesh.bin", data);
    const auto result = read(Format::gltf,
        R"({"asset":{"version":"2.0"},"buffers":[{"uri":"mesh.bin","byteLength":72}],)"
        R"("bufferViews":[{"buffer":0,"byteLength":36},{"buffer":0,"byteOffset":36,"byteLength":36}],)"
        R"("accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3"},{"bufferView":1,"componentType":5126,"count":3,"type":"VEC3"}],)"
        R"("meshes":[{"primitives":[{"attributes":{"POSITION":0,"NORMAL":1}}]}],)"
        R"("nodes":[{"mesh":0,"scale":[2,1,1],"rotation":[0,0,0.7071067811865476,0.7071067811865476]}]})",
        {fixture.path, {}});
    MT_CHECK(result.status);
    const auto vertex = result.mesh.vertices[1];
    MT_CHECK(std::abs(vertex.position[0]) < 1e-12);
    MT_CHECK(std::abs(vertex.position[1] - 2) < 1e-12);
    MT_CHECK(vertex.normal);
    MT_CHECK(std::abs((*vertex.normal)[0] + 2 / std::sqrt(5.0)) < 1e-12);
    MT_CHECK(std::abs((*vertex.normal)[1] - 1 / std::sqrt(5.0)) < 1e-12);
}

MT_TEST(gltf_caps_nested_json_and_node_depth) {
    std::string json(65, '[');
    json.append(65, ']');
    MT_EQ(read(Format::gltf, json).status.errorKey, "error.models.limit");
    FixtureDirectory fixture;
    fixture.put("mesh.bin", trianglePositions());
    std::string nodes = "\"nodes\":[";
    for (int i = 1; i < 65; ++i) nodes += "{\"children\":[" + std::to_string(i) + "]},";
    nodes += "{\"mesh\":0}]";
    MT_EQ(read(Format::gltf, sideGltf("mesh.bin", nodes), {fixture.path, {}}).status.errorKey, "error.models.limit");
}

class StoppingBuffer : public std::stringbuf {
public:
    explicit StoppingBuffer(std::stop_source& stop) : stop_(stop) {}

protected:
    std::streamsize xsputn(const char* data, std::streamsize count) override {
        stop_.request_stop();
        return std::stringbuf::xsputn(data, count);
    }

private:
    std::stop_source& stop_;
};

MT_TEST(write_checks_stop_after_emitting_bytes) {
    std::stop_source stop;
    StoppingBuffer buffer(stop);
    std::ostream out(&buffer);
    const auto status = writeMesh(Format::gltf, sample(), out, {nullptr, {}, stop.get_token()});
    MT_EQ(status.errorKey, "error.models.cancelled");
    MT_CHECK(!buffer.str().empty());
}

MT_TEST(public_api_reports_cancelled_empty_io_and_invalid_mesh) {
    std::stop_source stop;
    stop.request_stop();
    MT_EQ(read(Format::obj, "", {{}, stop.get_token()}).status.errorKey, "error.models.cancelled");
    MT_EQ(read(Format::obj, "").status.errorKey, "error.models.empty");
    std::ostringstream output;
    auto mesh = sample();
    MT_EQ(writeMesh(Format::obj, mesh, output, {nullptr, {}, stop.get_token()}).errorKey, "error.models.cancelled");
    MT_CHECK(output.str().empty());
    mesh.triangles[0].vertices[0] = 10;
    MT_EQ(writeMesh(Format::obj, mesh, output).errorKey, "error.models.invalid");
    output.setstate(std::ios::badbit);
    MT_EQ(writeMesh(Format::obj, sample(), output).errorKey, "error.models.io");
}

constexpr std::string_view packageTypes =
    R"(<?xml version="1.0" encoding="UTF-8"?><Types xmlns="http://schemas.openxmlformats.org/package/2006/content-types">)"
    R"(<Default Extension="rels" ContentType="application/vnd.openxmlformats-package.relationships+xml"/>)"
    R"(<Default Extension="model" ContentType="application/vnd.ms-package.3dmanufacturing-3dmodel+xml"/></Types>)";

std::string relationshipTo(std::string_view target) {
    return std::string(R"(<?xml version="1.0" encoding="UTF-8"?><Relationships xmlns="http://schemas.openxmlformats.org/package/2006/relationships">)"
        R"(<Relationship Id="r0" Type="http://schemas.microsoft.com/3dmanufacturing/2013/01/3dmodel" Target=")") +
        std::string(target) + R"("/></Relationships>)";
}

std::string package(const std::vector<std::pair<std::string, std::string>>& parts) {
    mt::formats::MemorySink sink(std::uint64_t{1} << 24);
    mt::formats::ZipWriter zip(sink);
    for (const auto& [name, text] : parts) MT_CHECK(zip.add(name, mt::formats::asBytes(text)));
    MT_CHECK(zip.finish());
    return std::string(mt::formats::asText(sink.bytes()));
}

std::string simplePackage(std::string_view model) {
    return package({{"[Content_Types].xml", std::string(packageTypes)}, {"_rels/.rels", relationshipTo("/3D/3dmodel.model")},
        {"3D/3dmodel.model", std::string(model)}});
}

bool closeTo(const Vec3& left, const Vec3& right) {
    for (std::size_t i = 0; i < 3; ++i) {
        if (std::abs(left[i] - right[i]) > 1e-9) return false;
    }
    return true;
}

constexpr std::string_view coreModel = R"(<model xmlns="http://schemas.microsoft.com/3dmanufacturing/core/2015/02")";

MT_TEST(threemf_round_trips_geometry_groups_materials_and_units) {
    std::ostringstream stream;
    const auto written = writeMesh(Format::threeMf, sample(), stream);
    MT_CHECK(written);
    MT_CHECK(has(written, "notice.models.attributes_lost"));
    MT_CHECK(has(written, "notice.models.normals_changed"));
    const auto data = stream.str();
    MT_CHECK(data.starts_with("PK"));
    const auto result = read(Format::threeMf, data);
    MT_CHECK(result.status);
    const auto& mesh = result.mesh;
    MT_EQ(mesh.vertices.size(), 3u);
    MT_EQ(mesh.triangles.size(), 1u);
    MT_EQ(mesh.unit, Unit::meter);
    MT_EQ(mesh.upAxis, UpAxis::z);
    MT_CHECK(closeTo(mesh.vertices[1].position, {1, 0, 0}));
    MT_CHECK(closeTo(mesh.vertices[2].position, {0, 0, 1}));
    MT_CHECK(!mesh.vertices[0].normal && !mesh.vertices[0].texcoord && !mesh.vertices[0].color);
    MT_EQ(mesh.groups, std::vector<std::string>{"Крыло"});
    MT_EQ(mesh.materials.size(), 1u);
    MT_EQ(mesh.materials[0].name, "Рубин");
    const auto& color = mesh.materials[0].baseColor;
    MT_CHECK(std::abs(color[0] - 0.5) < 0.003 && std::abs(color[1] - 0.25) < 0.003 && color[2] == 0 &&
        std::abs(color[3] - 0.5) < 0.003);
    MT_EQ(mesh.triangles[0].group, std::optional<std::uint32_t>{0u});
    MT_EQ(mesh.triangles[0].material, std::optional<std::uint32_t>{0u});
    MT_EQ(mesh.triangles[0].vertices, (std::array<std::uint32_t, 3>{0, 1, 2}));

    std::ostringstream again;
    MT_CHECK(writeMesh(Format::threeMf, mesh, again));
    const auto second = read(Format::threeMf, again.str());
    MT_CHECK(second.status);
    MT_CHECK(closeTo(second.mesh.vertices[2].position, {0, 0, 1}));
}

MT_TEST(threemf_reads_production_parts_components_mirroring_and_microns) {
    const std::string root = std::string(R"(<?xml version="1.0" encoding="UTF-8"?>)") +
        R"(<model unit="micron" requiredextensions="p" xmlns="http://schemas.microsoft.com/3dmanufacturing/core/2015/02")"
        R"( xmlns:p="http://schemas.microsoft.com/3dmanufacturing/production/2015/06" xmlns:s="urn:vendor">)"
        R"(<metadata name="Title">Сборка</metadata><s:extra><object id="9"/></s:extra><resources>)"
        R"(<object id="1" type="model"><components><component p:path="/3D/Objects/part%20one.model" objectid="5")"
        R"( transform="1 0 0 0 1 0 0 0 1 10 0 0"/></components></object></resources>)"
        R"(<build><item objectid="1" transform="-1 0 0 0 1 0 0 0 1 0 0 0"/></build></model>)";
    const std::string part = std::string(coreModel) + R"( unit="micron"><resources>)"
        R"(<basematerials id="2"><base name="Синий" displaycolor="#0000FF"/></basematerials>)"
        R"(<object id="5" name="Деталь" pid="2" pindex="0"><mesh><vertices>)"
        R"(<vertex x="0" y="0" z="0"/><vertex x="1000" y="0" z="0"/><vertex x="0" y="1000" z="0"/></vertices>)"
        R"(<triangles><triangle v1="0" v2="1" v3="2"/><triangle v1="0" v2="1" v3="1"/></triangles></mesh></object>)"
        R"(</resources><build/></model>)";
    const auto data = package({{"[Content_Types].xml", std::string(packageTypes)}, {"_rels/.rels", relationshipTo("/3D/main.model")},
        {"3D/main.model", root}, {"3D/Objects/part one.model", part}});
    const auto result = read(Format::threeMf, data);
    MT_CHECK(result.status);
    MT_CHECK(has(result.status, "notice.models.geometry_lost"));
    const auto& mesh = result.mesh;
    MT_EQ(mesh.unit, Unit::millimeter);
    MT_EQ(mesh.upAxis, UpAxis::z);
    MT_EQ(mesh.vertices.size(), 3u);
    MT_EQ(mesh.triangles.size(), 1u);
    MT_CHECK(closeTo(mesh.vertices[0].position, {-0.01, 0, 0}));
    MT_CHECK(closeTo(mesh.vertices[1].position, {-1.01, 0, 0}));
    MT_CHECK(closeTo(mesh.vertices[2].position, {-0.01, 1, 0}));
    MT_EQ(mesh.triangles[0].vertices, (std::array<std::uint32_t, 3>{0, 2, 1}));
    MT_EQ(mesh.groups, std::vector<std::string>{"Деталь"});
    MT_EQ(mesh.materials.size(), 1u);
    MT_EQ(mesh.materials[0].name, "Синий");
    MT_CHECK((mesh.materials[0].baseColor == Color{0, 0, 1, 1}));
    MT_EQ(mesh.triangles[0].material, std::optional<std::uint32_t>{0u});
}

MT_TEST(threemf_rejects_extensions_cycles_missing_parts_and_empty_builds) {
    const auto mesh = std::string(R"(<object id="1"><mesh><vertices><vertex x="0" y="0" z="0"/><vertex x="1" y="0" z="0"/>)"
        R"(<vertex x="0" y="1" z="0"/></vertices><triangles><triangle v1="0" v2="1" v3="2"/></triangles></mesh></object>)");
    MT_CHECK(read(Format::threeMf, simplePackage(std::string(coreModel) + "><resources>" + mesh +
        R"(</resources><build><item objectid="1"/></build></model>)")).status);
    MT_EQ(read(Format::threeMf, simplePackage(std::string(coreModel) +
        R"( requiredextensions="b" xmlns:b="http://schemas.microsoft.com/3dmanufacturing/beamlattice/2017/02"><resources>)" +
        mesh + R"(</resources><build><item objectid="1"/></build></model>)")).status.errorKey, "error.models.unsupported");
    MT_EQ(read(Format::threeMf, simplePackage(std::string(coreModel) + "><resources>" + mesh +
        R"(<object id="2"><components><component objectid="3"/></components></object>)"
        R"(<object id="3"><components><component objectid="2"/></components></object>)"
        R"(</resources><build><item objectid="2"/></build></model>)")).status.errorKey, "error.models.limit");
    MT_EQ(read(Format::threeMf, simplePackage(std::string(coreModel) +
        R"( xmlns:p="http://schemas.microsoft.com/3dmanufacturing/production/2015/06"><resources>)"
        R"(<object id="2"><components><component p:path="/3D/none.model" objectid="1"/></components></object>)"
        R"(</resources><build><item objectid="2"/></build></model>)")).status.errorKey, "error.models.reference");
    MT_EQ(read(Format::threeMf, simplePackage(std::string(coreModel) + "><resources>" + mesh +
        R"(</resources><build/></model>)")).status.errorKey, "error.models.empty");
    MT_EQ(read(Format::threeMf, simplePackage(std::string(coreModel) + "><resources>" +
        R"(<object id="1"><mesh><vertices><vertex x="0" y="0" z="0"/></vertices><triangles><triangle v1="0" v2="1" v3="2"/>)"
        R"(</triangles></mesh></object></resources><build><item objectid="1"/></build></model>)")).status.errorKey,
        "error.models.invalid");
    MT_EQ(read(Format::threeMf, package({{"[Content_Types].xml", std::string(packageTypes)}})).status.errorKey,
        "error.models.invalid");
    MT_EQ(read(Format::threeMf, "not a zip").status.errorKey, "error.models.invalid");
}

MT_TEST(threemf_file_output_splits_groups_into_objects) {
    auto mesh = sample();
    mesh.vertices.push_back({{0, 0, 1}});
    mesh.groups.push_back("Хвост");
    mesh.triangles.push_back({{0, 1, 3}, 1u, std::nullopt});
    mesh.triangles.push_back({{1, 1, 3}, 1u, std::nullopt});
    FixtureDirectory folder;
    const auto output = writeMeshFile(Format::threeMf, mesh, folder.path / "out.3mf");
    MT_CHECK(output.status);
    MT_CHECK(has(output.status, "notice.models.geometry_lost"));
    std::ifstream file(output.path, std::ios::binary);
    std::ostringstream bytes;
    bytes << file.rdbuf();
    file.close();
    std::filesystem::remove(output.path);
    const auto result = read(Format::threeMf, bytes.str());
    MT_CHECK(result.status);
    MT_EQ(result.mesh.triangles.size(), 2u);
    MT_EQ(result.mesh.vertices.size(), 6u);
    MT_EQ(result.mesh.groups, (std::vector<std::string>{"Крыло", "Хвост"}));
    MT_EQ(result.mesh.triangles[1].group, std::optional<std::uint32_t>{1u});
    MT_CHECK(!result.mesh.triangles[1].material);
}

}
