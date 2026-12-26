#include "detail.h"

#include <map>
#include <set>

namespace mt::models::detail {
namespace {

Vec3 binaryVector(std::string_view& input) {
    Vec3 result{};
    for (auto& value : result) value = std::bit_cast<float>(binaryUnsigned<std::uint32_t>(bytes(input, 4)));
    require(finite(result));
    return result;
}

void addFacet(Mesh& mesh, const Vec3& normal, const std::array<Vec3, 3>& positions,
              std::optional<std::uint32_t> group = {}) {
    Triangle triangle{};
    triangle.group = group;
    for (std::size_t i = 0; i < positions.size(); ++i) {
        Vertex vertex{};
        vertex.position = positions[i];
        if (normal != Vec3{}) vertex.normal = normal;
        triangle.vertices[i] = append(mesh.vertices, vertex);
    }
    append(mesh.triangles, triangle);
}

bool binaryLength(std::string_view input) {
    return input.size() >= 84 &&
        static_cast<std::uint64_t>(binaryUnsigned<std::uint32_t>(input.substr(80, 4))) * 50 == input.size() - 84;
}

Mesh binaryStl(std::string_view input, Work& work) {
    const auto header = bytes(input, 80);
    if (header.find("COLOR=") != header.npos || header.find("MATERIAL=") != header.npos) {
        work.notice("notice.models.materials_lost");
    }
    const auto count = binaryUnsigned<std::uint32_t>(bytes(input, 4));
    require(count <= maxItems / 3, Error::limit);
    require(input.size() == static_cast<std::size_t>(count) * 50);
    Mesh mesh;
    mesh.vertices.reserve(static_cast<std::size_t>(count) * 3);
    mesh.triangles.reserve(count);
    for (std::uint32_t i = 0; i < count; ++i) {
        work.check();
        const auto normal = binaryVector(input);
        std::array<Vec3, 3> positions{};
        for (auto& position : positions) position = binaryVector(input);
        if (binaryUnsigned<std::uint16_t>(bytes(input, 2)) != 0) work.notice("notice.models.attributes_lost");
        addFacet(mesh, normal, positions);
    }
    return mesh;
}

std::string_view nextLine(std::string_view& input, Work& work) {
    while (!input.empty()) {
        work.check();
        if (auto value = line(input); !value.empty()) return value;
    }
    return {};
}

Mesh textStl(std::string_view input, Work& work) {
    input = textInput(input);
    Mesh mesh;
    std::map<std::string, std::uint32_t, std::less<>> groups;
    for (auto header = nextLine(input, work); !header.empty(); header = nextLine(input, work)) {
        require(take(header) == "solid");
        const auto name = trim(header);
        validateName(name);
        std::optional<std::uint32_t> group;
        if (!name.empty()) {
            const auto found = groups.find(name);
            if (found != groups.end()) group = found->second;
            else {
                group = append(mesh.groups, std::string(name), maxNames);
                groups.emplace(name, *group);
            }
        }
        for (;;) {
            auto facet = nextLine(input, work);
            const auto key = take(facet);
            if (key == "endsolid") {
                require(trim(facet).empty() || trim(facet) == name);
                break;
            }
            require(key == "facet" && take(facet) == "normal");
            const auto normal = numbers<3>(facet);
            require(trim(facet).empty());
            auto loop = nextLine(input, work);
            require(take(loop) == "outer" && take(loop) == "loop" && trim(loop).empty());
            std::array<Vec3, 3> positions{};
            for (auto& position : positions) {
                auto vertex = nextLine(input, work);
                require(take(vertex) == "vertex");
                position = numbers<3>(vertex);
                require(trim(vertex).empty());
            }
            require(nextLine(input, work) == "endloop" && nextLine(input, work) == "endfacet");
            addFacet(mesh, normal, positions, group);
        }
    }
    return mesh;
}

Vec3 normalFor(const Mesh& mesh, const Triangle& triangle, Work& work) {
    const auto& a = mesh.vertices[triangle.vertices[0]];
    const auto& b = mesh.vertices[triangle.vertices[1]];
    const auto& c = mesh.vertices[triangle.vertices[2]];
    if (a.normal && a.normal == b.normal && a.normal == c.normal) return *a.normal;
    if (a.normal || b.normal || c.normal) work.notice("notice.models.normals_changed");
    return faceNormal(a.position, b.position, c.position);
}

void putVector(std::ostream& out, const Vec3& vector) {
    for (const auto value : vector) putBinary(out, std::bit_cast<std::uint32_t>(float32(value)));
}

std::vector<std::string> solidNames(const Mesh& mesh, Work& work) {
    std::set<std::string, std::less<>> used;
    std::vector<std::string> names;
    std::size_t generated = 0;
    for (const auto& original : mesh.groups) {
        work.check();
        auto name = std::string(trim(original));
        while (name.empty() || !used.insert(name).second) name = "solid_" + std::to_string(generated++);
        if (name != original) work.notice("notice.models.names_changed");
        names.push_back(std::move(name));
    }
    return names;
}

void solid(std::ostream& out, std::string_view record, std::string_view name) {
    emit(out, record);
    if (!name.empty()) {
        emit(out, " ");
        emit(out, name);
    }
    emit(out, "\n");
}

}

Mesh readStl(Format format, std::istream& stream, Work& work) {
    const auto data = load(stream, work);
    const std::string_view input = data;
    if (format == Format::stlBinary || (format == Format::stl && binaryLength(input))) return binaryStl(input, work);
    if (format == Format::stl) {
        auto start = trim(input.substr(0, (std::min)(input.size(), maxLine)));
        if (start.starts_with("\xef\xbb\xbf")) start.remove_prefix(3);
        if (take(start) != "solid") return binaryStl(input, work);
    }
    return textStl(input, work);
}

void writeStl(Format format, const Mesh& mesh, std::ostream& out, Work& work) {
    require(mesh.triangles.size() <= maxItems / 3, Error::limit);
    lostMaterials(mesh, work);
    if (mesh.unit != Unit::unknown || mesh.upAxis != UpAxis::unknown) work.notice("notice.models.metadata_lost");
    for (const auto& vertex : mesh.vertices) {
        work.check();
        if (vertex.texcoord || vertex.color) work.notice("notice.models.attributes_lost");
    }
    const bool binary = format != Format::stlText;
    if (binary) {
        lostGroups(mesh, work);
        const std::array<char, 80> header{};
        emit(out, {header.data(), header.size()});
        putBinary(out, static_cast<std::uint32_t>(mesh.triangles.size()));
    }
    const auto names = binary ? std::vector<std::string>{} : solidNames(mesh, work);
    std::vector<bool> used(names.size());
    std::optional<std::uint32_t> current;
    bool open = false;
    const auto name = [&] { return current ? std::string_view(names[*current]) : std::string_view{}; };
    for (const auto& triangle : mesh.triangles) {
        work.check();
        const auto normal = normalFor(mesh, triangle, work);
        if (binary) {
            putVector(out, normal);
            for (const auto index : triangle.vertices) putVector(out, mesh.vertices[index].position);
            putBinary(out, std::uint16_t{0});
        } else {
            if (!open || current != triangle.group) {
                if (open) solid(out, "endsolid", name());
                current = triangle.group;
                if (current) used[*current] = true;
                solid(out, "solid", name());
                open = true;
            }
            emit(out, "  facet normal");
            putNumbers(out, normal);
            emit(out, "\n    outer loop\n");
            for (const auto index : triangle.vertices) {
                emit(out, "      vertex");
                putNumbers(out, mesh.vertices[index].position);
                emit(out, "\n");
            }
            emit(out, "    endloop\n  endfacet\n");
        }
    }
    if (open) solid(out, "endsolid", name());
    if (std::ranges::find(used, false) != used.end()) lostGroups(mesh, work);
}

}
