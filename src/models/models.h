#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <iosfwd>
#include <optional>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

namespace mt::models {

enum class Format { stl, stlText, stlBinary, obj, ply, plyText, plyLittleEndian, plyBigEndian, gltf, glb, threeMf };
enum class Unit { unknown, meter, centimeter, millimeter, inch, foot };
enum class UpAxis { unknown, x, y, z };

using Vec2 = std::array<double, 2>;
using Vec3 = std::array<double, 3>;
using Color = std::array<double, 4>;

struct Vertex {
    Vec3 position{};
    std::optional<Vec3> normal;
    std::optional<Vec2> texcoord;
    std::optional<Color> color;
};

struct Triangle {
    std::array<std::uint32_t, 3> vertices{};
    std::optional<std::uint32_t> group;
    std::optional<std::uint32_t> material;
};

struct Material {
    std::string name;
    Color baseColor{1, 1, 1, 1};
};

struct Mesh {
    std::vector<Vertex> vertices;
    std::vector<Triangle> triangles;
    std::vector<std::string> groups;
    std::vector<Material> materials;
    Unit unit = Unit::unknown;
    UpAxis upAxis = UpAxis::unknown;
};

struct Status {
    std::string_view errorKey;
    std::vector<std::string_view> notices;
    explicit operator bool() const noexcept { return errorKey.empty(); }
};

struct ReadResult {
    Mesh mesh;
    Status status;
};

using Progress = std::function<void(std::uint64_t done, std::uint64_t total)>;

struct ReadOptions {
    std::filesystem::path sourceDirectory;
    std::stop_token stop;
    Progress progress;
};

struct WriteOptions {
    std::ostream* objMaterials = nullptr;
    std::string_view objMaterialFile;
    std::stop_token stop;
    Progress progress;
};

struct FileResult {
    std::filesystem::path path;
    Status status;
};

ReadResult readMesh(Format format, std::istream& input, const ReadOptions& options = {}) noexcept;
Status writeMesh(Format format, const Mesh& mesh, std::ostream& output, const WriteOptions& options = {}) noexcept;
FileResult writeMeshFile(Format format, const Mesh& mesh, const std::filesystem::path& output,
    const WriteOptions& options = {}) noexcept;

}
