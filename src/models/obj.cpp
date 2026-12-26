#include "detail.h"

#include <map>
#include <set>

namespace mt::models::detail {
namespace {

using Names = std::map<std::string, std::uint32_t, std::less<>>;

std::uint32_t positionIndex(std::string_view value, std::size_t size) {
    const auto index = number<std::int64_t>(value);
    require(index != 0 && index >= -static_cast<std::int64_t>(size) && index <= static_cast<std::int64_t>(size));
    return static_cast<std::uint32_t>(index < 0 ? static_cast<std::int64_t>(size) + index : index - 1);
}

struct Corner {
    std::uint32_t position;
    std::optional<std::uint32_t> texcoord;
    std::optional<std::uint32_t> normal;
    auto operator<=>(const Corner&) const = default;
};

Corner corner(std::string_view token, std::size_t positions, std::size_t texcoords, std::size_t normals) {
    const auto slash = token.find('/');
    Corner result{positionIndex(token.substr(0, slash), positions), {}, {}};
    if (slash == token.npos) return result;
    token.remove_prefix(slash + 1);
    const auto second = token.find('/');
    const auto uv = token.substr(0, second);
    if (!uv.empty()) result.texcoord = positionIndex(uv, texcoords);
    if (second != token.npos) result.normal = positionIndex(token.substr(second + 1), normals);
    else require(result.texcoord.has_value());
    return result;
}

std::string_view uncomment(std::string_view value) {
    return trim(value.substr(0, value.find('#')));
}

std::uint32_t materialIndex(Mesh& mesh, Names& names, std::string_view name) {
    validateName(name);
    auto found = names.find(name);
    if (found != names.end()) return found->second;
    const auto index = append(mesh.materials, Material{std::string(name)}, maxNames);
    names.emplace(name, index);
    return index;
}

std::uint32_t groupIndex(Mesh& mesh, Names& names, std::string_view name) {
    validateName(name);
    auto found = names.find(name);
    if (found != names.end()) return found->second;
    const auto index = append(mesh.groups, std::string(name), maxNames);
    names.emplace(name, index);
    return index;
}

void readMtl(std::string_view input, Mesh& mesh, Names& names, std::set<std::uint32_t>& defined, Work& work) {
    input = textInput(input);
    Material* material = nullptr;
    while (!input.empty()) {
        work.check();
        auto fields = uncomment(line(input));
        const auto key = take(fields);
        if (key.empty()) continue;
        if (key == "newmtl") {
            fields = trim(fields);
            require(!fields.empty());
            const auto index = materialIndex(mesh, names, fields);
            if (!defined.insert(index).second) work.notice("notice.models.materials_lost");
            material = &mesh.materials[index];
            material->baseColor = {1, 1, 1, 1};
        } else if (key == "Kd") {
            require(material);
            const auto rgb = numbers<3>(fields);
            require(trim(fields).empty() && colorRange(rgb));
            std::ranges::copy(rgb, material->baseColor.begin());
        } else if (key == "d" || key == "Tr") {
            require(material);
            const auto token = take(fields);
            const auto value = number<double>(token == "-halo" ? take(fields) : token);
            require(trim(fields).empty() && value >= 0 && value <= 1);
            material->baseColor[3] = key == "Tr" ? 1 - value : value;
            if (token == "-halo") work.notice("notice.models.materials_lost");
        } else {
            work.notice("notice.models.materials_lost");
        }
    }
}

class ObjReader {
public:
    ObjReader(const ReadOptions& options, Work& work) : options_(options), work_(work) {}

    Mesh read(std::string_view input) {
        input = textInput(input);
        while (!input.empty()) {
            work_.check();
            auto value = line(input);
            if (value.starts_with('#')) parseMetadata(value.substr(1), mesh_);
            value = uncomment(value);
            while (value.ends_with('\\')) {
                std::string combined;
                do {
                    work_.check();
                    require(!input.empty());
                    combined.append(value.substr(0, value.size() - 1));
                    combined += ' ';
                    value = uncomment(line(input));
                    require(combined.size() + value.size() <= maxLine, Error::limit);
                } while (value.ends_with('\\'));
                combined += value;
                record(combined);
                value = {};
            }
            record(value);
        }
        for (std::size_t i = 0; i < positions_.size(); ++i) {
            work_.check();
            if (!used_[i]) append(mesh_.vertices, positions_[i]);
        }
        if (std::ranges::any_of(usedMaterials_, [&](auto index) { return !defined_.contains(index); })) {
            work_.notice("notice.models.material_missing");
        }
        return std::move(mesh_);
    }

private:
    void position(std::string_view fields) {
        Vertex vertex{};
        vertex.position = numbers<3>(fields);
        std::array<double, 4> extra{};
        std::size_t count = 0;
        for (auto token = take(fields); !token.empty(); token = take(fields)) {
            require(count < extra.size());
            extra[count++] = number<double>(token);
        }
        if (count == 1) {
            require(extra[0] != 0);
            for (auto& component : vertex.position) component /= extra[0];
        } else if (count == 3 || count == 4) {
            vertex.color = Color{extra[0], extra[1], extra[2], count == 4 ? extra[3] : 1};
            require(colorRange(*vertex.color));
        } else {
            require(count == 0);
        }
        require(finite(vertex.position));
        append(positions_, vertex);
        used_.push_back(false);
    }

    void texcoord(std::string_view fields) {
        const auto u = number<double>(take(fields));
        const auto v = take(fields);
        const auto uv = Vec2{u, 1 - (v.empty() ? 0 : number<double>(v))};
        const auto w = take(fields);
        if (!w.empty() && number<double>(w) != 0) work_.notice("notice.models.attributes_lost");
        require(trim(fields).empty());
        append(texcoords_, uv);
    }

    void face(std::string_view fields) {
        std::vector<std::uint32_t> polygon;
        for (auto token = take(fields); !token.empty(); token = take(fields)) {
            require(polygon.size() < maxPolygon, Error::limit);
            const auto key = corner(token, positions_.size(), texcoords_.size(), normals_.size());
            auto found = corners_.find(key);
            if (found == corners_.end()) {
                auto vertex = positions_[key.position];
                if (key.texcoord) vertex.texcoord = texcoords_[*key.texcoord];
                if (key.normal) vertex.normal = normals_[*key.normal];
                used_[key.position] = true;
                const auto index = append(mesh_.vertices, vertex);
                found = corners_.emplace(key, index).first;
            }
            polygon.push_back(found->second);
        }
        Triangle triangle{};
        triangle.group = group_ ? group_ : object_;
        triangle.material = material_;
        triangulate(mesh_, polygon, triangle, work_);
    }

    void library(std::string_view fields) {
        fields = trim(fields);
        require(!fields.empty());
        if (!fields.starts_with('"') && fields.find(' ') != fields.npos && safeReference(fields)) {
            if (libraries_.contains(fields)) return;
            if (auto data = loadSide(options_.sourceDirectory, fields, false, work_, true)) {
                require(libraries_.size() < 128, Error::limit);
                libraries_.emplace(fields);
                readMtl(*data, mesh_, materials_, defined_, work_);
                return;
            }
        }
        while (!fields.empty()) {
            std::string_view name;
            if (fields.starts_with('"')) {
                fields.remove_prefix(1);
                const auto end = fields.find('"');
                require(end != fields.npos && (end + 1 == fields.size() || trim(fields.substr(end + 1)) != fields.substr(end + 1)));
                name = fields.substr(0, end);
                fields.remove_prefix(end + 1);
            } else {
                name = take(fields);
            }
            require(safeReference(name), Error::reference);
            require(libraries_.size() < 128 || libraries_.contains(name), Error::limit);
            if (libraries_.emplace(name).second) {
                auto data = loadSide(options_.sourceDirectory, name, false, work_, true);
                if (data) readMtl(*data, mesh_, materials_, defined_, work_);
                else work_.notice("notice.models.material_missing");
            }
            fields = trim(fields);
        }
    }

    void record(std::string_view fields) {
        const auto key = take(fields);
        if (key == "v") position(fields);
        else if (key == "vn") {
            append(normals_, numbers<3>(fields));
            require(trim(fields).empty());
        } else if (key == "vt") texcoord(fields);
        else if (key == "f") face(fields);
        else if (key == "g" || key == "o") {
            auto& current = key == "g" ? group_ : object_;
            fields = trim(fields);
            current.reset();
            if (!fields.empty()) current = groupIndex(mesh_, groups_, fields);
            if (key == "o") group_.reset();
            else if (fields.find_first_of(" \t") != fields.npos) work_.notice("notice.models.groups_lost");
        } else if (key == "usemtl") {
            fields = trim(fields);
            material_.reset();
            if (!fields.empty() && (fields != "off" || materials_.contains(fields))) {
                material_ = materialIndex(mesh_, materials_, fields);
                usedMaterials_.insert(*material_);
            }
        } else if (key == "mtllib") library(fields);
        else if (key == "s") {
            if (trim(fields) != "off" && trim(fields) != "0") work_.notice("notice.models.attributes_lost");
        } else if (!key.empty()) work_.notice("notice.models.geometry_lost");
    }

    const ReadOptions& options_;
    Work& work_;
    Mesh mesh_;
    Names groups_;
    Names materials_;
    std::set<std::uint32_t> defined_;
    std::set<std::uint32_t> usedMaterials_;
    std::set<std::string, std::less<>> libraries_;
    std::vector<Vertex> positions_;
    std::vector<bool> used_;
    std::vector<Vec2> texcoords_;
    std::vector<Vec3> normals_;
    std::map<Corner, std::uint32_t> corners_;
    std::optional<std::uint32_t> group_;
    std::optional<std::uint32_t> object_;
    std::optional<std::uint32_t> material_;
};

std::string uniqueName(std::set<std::string, std::less<>>& used, std::string name,
                       std::string_view prefix, std::size_t& generated) {
    while (name.empty() || !used.insert(name).second) name = std::string(prefix) + std::to_string(generated++);
    return name;
}

std::vector<std::string> materialNames(const Mesh& mesh, Work& work) {
    std::set<std::string, std::less<>> used;
    std::size_t generated = 0;
    std::vector<std::string> names;
    for (const auto& material : mesh.materials) {
        work.check();
        const auto& original = material.name;
        const bool valid = original != "off" && trim(original) == original && original.find('#') == original.npos &&
            !original.ends_with('\\');
        auto name = uniqueName(used, valid ? original : std::string{}, "material_", generated);
        if (name != original) work.notice("notice.models.names_changed");
        names.push_back(std::move(name));
    }
    return names;
}

void writeMtl(const Mesh& mesh, std::ostream& out, const std::vector<std::string>& names, Work& work) {
    for (std::size_t i = 0; i < names.size(); ++i) {
        work.check();
        const auto color = mesh.materials[i].baseColor;
        emit(out, "newmtl ");
        emit(out, names[i]);
        emit(out, "\nKd");
        putNumbers(out, Vec3{color[0], color[1], color[2]});
        emit(out, "\nd ");
        putNumber(out, color[3]);
        emit(out, "\n");
    }
}

}

Mesh readObj(std::string_view input, const ReadOptions& options, Work& work) {
    return ObjReader(options, work).read(input);
}

void writeObj(const Mesh& mesh, std::ostream& out, const WriteOptions& options, Work& work) {
    std::vector<std::string> names;
    if (!mesh.materials.empty() && options.objMaterials) {
        require(options.objMaterials != &out && options.objMaterials->good(), Error::io);
        require(safeReference(options.objMaterialFile) && options.objMaterialFile.find('#') == options.objMaterialFile.npos,
            Error::reference);
        names = materialNames(mesh, work);
        writeMtl(mesh, *options.objMaterials, names, work);
        emit(out, "mtllib ");
        if (options.objMaterialFile.find(' ') != options.objMaterialFile.npos) emit(out, "\"");
        emit(out, options.objMaterialFile);
        if (options.objMaterialFile.find(' ') != options.objMaterialFile.npos) emit(out, "\"");
        emit(out, "\n");
    } else {
        lostMaterials(mesh, work);
    }
    putMetadata(out, mesh, "# ");
    std::vector<std::uint32_t> uv(mesh.vertices.size());
    std::vector<std::uint32_t> normals(mesh.vertices.size());
    std::uint32_t nextUv = 0;
    std::uint32_t nextNormal = 0;
    for (std::size_t i = 0; i < mesh.vertices.size(); ++i) {
        work.check();
        const auto& vertex = mesh.vertices[i];
        emit(out, "v");
        putNumbers(out, vertex.position);
        if (vertex.color) putNumbers(out, *vertex.color);
        emit(out, "\n");
        if (vertex.texcoord) {
            uv[i] = ++nextUv;
            emit(out, "vt");
            putNumbers(out, Vec2{(*vertex.texcoord)[0], 1 - (*vertex.texcoord)[1]});
            emit(out, "\n");
        }
        if (vertex.normal) {
            normals[i] = ++nextNormal;
            emit(out, "vn");
            putNumbers(out, *vertex.normal);
            emit(out, "\n");
        }
    }
    std::optional<std::uint32_t> group;
    std::optional<std::uint32_t> material;
    std::vector<std::string> groups;
    std::set<std::string, std::less<>> usedGroups;
    std::size_t generated = 0;
    for (const auto& original : mesh.groups) {
        work.check();
        std::string name(trim(original));
        for (auto& ch : name) {
            if (ch == '#' || ch == '\\' || ch == ' ') ch = '_';
        }
        name = uniqueName(usedGroups, std::move(name), "group_", generated);
        if (name != original) work.notice("notice.models.names_changed");
        groups.push_back(std::move(name));
    }
    for (const auto& triangle : mesh.triangles) {
        work.check();
        if (group != triangle.group) {
            group = triangle.group;
            emit(out, "g");
            if (group) {
                emit(out, " ");
                emit(out, groups[*group]);
            }
            emit(out, "\n");
        }
        if (!names.empty() && material != triangle.material) {
            material = triangle.material;
            emit(out, "usemtl ");
            emit(out, material ? std::string_view(names[*material]) : std::string_view("off"));
            emit(out, "\n");
        }
        emit(out, "f");
        for (const auto index : triangle.vertices) {
            emit(out, " ");
            putIndex(out, index + 1);
            if (uv[index] || normals[index]) {
                emit(out, "/");
                if (uv[index]) putIndex(out, uv[index]);
                if (normals[index]) {
                    emit(out, "/");
                    putIndex(out, normals[index]);
                }
            }
        }
        emit(out, "\n");
    }
}

}
