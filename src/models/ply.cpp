#include "detail.h"

#include <map>
#include <set>

namespace mt::models::detail {
namespace {

enum class Encoding { text, little, big };
enum class Scalar { i8, u8, i16, u16, i32, u32, f32, f64 };

struct Property {
    std::string name;
    Scalar type;
    std::optional<Scalar> count;
};

struct Element {
    std::string name;
    std::size_t count;
    std::vector<Property> properties;
};

struct Header {
    Encoding encoding;
    std::vector<Element> elements;
};

Scalar scalar(std::string_view name) {
    if (name == "char" || name == "int8") return Scalar::i8;
    if (name == "uchar" || name == "uint8") return Scalar::u8;
    if (name == "short" || name == "int16") return Scalar::i16;
    if (name == "ushort" || name == "uint16") return Scalar::u16;
    if (name == "int" || name == "int32") return Scalar::i32;
    if (name == "uint" || name == "uint32") return Scalar::u32;
    if (name == "float" || name == "float32") return Scalar::f32;
    if (name == "double" || name == "float64") return Scalar::f64;
    throw Error::unsupported;
}

Encoding encoding(Format format) {
    if (format == Format::plyText) return Encoding::text;
    if (format == Format::plyBigEndian) return Encoding::big;
    return Encoding::little;
}

Encoding getEncoding(std::string_view fields) {
    const auto key = take(fields);
    require(take(fields) == "1.0" && trim(fields).empty(), Error::unsupported);
    if (key == "ascii") return Encoding::text;
    if (key == "binary_little_endian") return Encoding::little;
    if (key == "binary_big_endian") return Encoding::big;
    throw Error::unsupported;
}

Header header(std::string_view& input, Mesh& mesh, Work& work) {
    const auto initial = input.size();
    if (input.starts_with("\xef\xbb\xbf")) input.remove_prefix(3);
    require(line(input) == "ply");
    auto fields = line(input);
    require(take(fields) == "format");
    Header result{getEncoding(fields), {}};
    std::set<std::string, std::less<>> elements;
    std::set<std::string, std::less<>> properties;
    std::size_t rows = 0;
    for (;;) {
        work.check();
        require(!input.empty());
        fields = line(input);
        require(initial - input.size() <= maxLine, Error::limit);
        const auto key = take(fields);
        if (key == "end_header") {
            require(trim(fields).empty());
            return result;
        }
        if (key == "comment" || key == "obj_info") {
            parseMetadata(fields, mesh);
            continue;
        }
        if (key == "element") {
            const auto name = take(fields);
            const auto count = number<std::size_t>(take(fields));
            validateName(name);
            require(!name.empty() && trim(fields).empty() && elements.emplace(name).second);
            require(result.elements.size() < 64 && count <= maxItems && count <= 2 * maxItems - rows, Error::limit);
            rows += count;
            result.elements.push_back({std::string(name), count, {}});
            properties.clear();
            continue;
        }
        require(key == "property" && !result.elements.empty());
        const auto type = take(fields);
        std::optional<Scalar> count;
        if (type == "list") {
            count = scalar(take(fields));
            require(*count < Scalar::f32);
        }
        const auto value = scalar(type == "list" ? take(fields) : type);
        const auto name = take(fields);
        validateName(name);
        require(!name.empty() && trim(fields).empty() && properties.emplace(name).second);
        auto& element = result.elements.back();
        require(element.properties.size() < 64, Error::limit);
        element.properties.push_back({std::string(name), value, count});
    }
}

class Body {
public:
    Body(std::string_view input, Encoding encoding, Work& work)
        : input_(input), encoding_(encoding), work_(work) {}

    double value(Scalar type) {
        require(++values_ <= 32'000'000, Error::limit);
        if ((values_ & 4095) == 0) work_.check();
        switch (type) {
        case Scalar::i8: return read<std::int8_t>();
        case Scalar::u8: return read<std::uint8_t>();
        case Scalar::i16: return read<std::int16_t>();
        case Scalar::u16: return read<std::uint16_t>();
        case Scalar::i32: return read<std::int32_t>();
        case Scalar::u32: return read<std::uint32_t>();
        case Scalar::f32: return real<float, std::uint32_t>();
        case Scalar::f64: return real<double, std::uint64_t>();
        }
        throw Error::invalid;
    }

    void finish() const {
        require(encoding_ == Encoding::text ? trim(input_).empty() : input_.empty());
    }

private:
    template<class Int>
    Int read() {
        if (encoding_ == Encoding::text) return number<Int>(token());
        return std::bit_cast<Int>(binaryUnsigned<std::make_unsigned_t<Int>>(bytes(input_, sizeof(Int)), encoding_ == Encoding::big));
    }

    template<class Real, class UInt>
    double real() {
        if (encoding_ == Encoding::text) return number<Real>(token());
        const auto result = std::bit_cast<Real>(read<UInt>());
        require(std::isfinite(result));
        return result;
    }

    std::string_view token() {
        const auto result = take(input_);
        require(result.size() <= 128, Error::limit);
        return result;
    }

    std::string_view input_;
    Encoding encoding_;
    Work& work_;
    std::size_t values_ = 0;
};

enum class Field { x, y, z, nx, ny, nz, u, v, red, green, blue, alpha, hasNormal, hasUv, hasColor, other };

Field vertexField(std::string_view name) {
    constexpr std::array<std::string_view, 15> names{"x", "y", "z", "nx", "ny", "nz", "u", "v", "red",
        "green", "blue", "alpha", "mt_has_normal", "mt_has_uv", "mt_has_color"};
    const auto found = std::ranges::find(names, name);
    if (found != names.end()) return static_cast<Field>(found - names.begin());
    if (name == "s" || name == "texture_u") return Field::u;
    if (name == "t" || name == "texture_v") return Field::v;
    return Field::other;
}

double componentColor(Scalar type, double value) {
    switch (type) {
    case Scalar::u8: value /= 255; break;
    case Scalar::u16: value /= 65535; break;
    case Scalar::u32: value /= 4294967295.0; break;
    case Scalar::i8: value /= 127; break;
    case Scalar::i16: value /= 32767; break;
    case Scalar::i32: value /= 2147483647; break;
    default: break;
    }
    require(value >= 0 && value <= 1);
    return value;
}

std::size_t listCount(const Property& property, Body& body, std::size_t limit) {
    const auto count = body.value(*property.count);
    require(count >= 0);
    require(count <= static_cast<double>(limit), Error::limit);
    return static_cast<std::size_t>(count);
}

void discard(const Property& property, Body& body) {
    const auto count = property.count ? listCount(property, body, 4096) : 1;
    for (std::size_t i = 0; i < count; ++i) body.value(property.type);
}

void readVertices(const Element& element, Body& body, Mesh& mesh, Work& work) {
    std::array<bool, static_cast<std::size_t>(Field::other)> present{};
    std::vector<Field> fields;
    for (const auto& property : element.properties) {
        const auto field = vertexField(property.name);
        fields.push_back(field);
        if (field == Field::other) {
            work.notice("notice.models.attributes_lost");
            continue;
        }
        const auto index = static_cast<std::size_t>(field);
        require(!property.count && !present[index]);
        present[index] = true;
    }
    const auto complete = [&](std::size_t first, std::size_t count) {
        bool all = true;
        bool some = false;
        for (std::size_t i = first; i < first + count; ++i) {
            all = all && present[i];
            some = some || present[i];
        }
        require(!some || all);
        return all;
    };
    require(complete(0, 3));
    const auto normal = complete(3, 3);
    const auto uv = complete(6, 2);
    const auto color = complete(8, 3);
    require((normal || !present[12]) && (uv || !present[13]) && (color || (!present[11] && !present[14])));
    mesh.vertices.reserve(element.count);
    for (std::size_t row = 0; row < element.count; ++row) {
        work.check();
        std::array<double, static_cast<std::size_t>(Field::other)> values{};
        std::fill(values.begin() + 11, values.end(), 1);
        for (std::size_t i = 0; i < fields.size(); ++i) {
            const auto& property = element.properties[i];
            if (fields[i] == Field::other) {
                discard(property, body);
                continue;
            }
            const auto column = static_cast<std::size_t>(fields[i]);
            auto value = body.value(property.type);
            if (column >= 8 && column <= 11) value = componentColor(property.type, value);
            if (column >= 12) require(value == 0 || value == 1);
            values[column] = value;
        }
        Vertex vertex{};
        vertex.position = {values[0], values[1], values[2]};
        if (normal && values[12] == 1) vertex.normal = Vec3{values[3], values[4], values[5]};
        if (uv && values[13] == 1) vertex.texcoord = Vec2{values[6], values[7]};
        if (color && values[14] == 1) vertex.color = Color{values[8], values[9], values[10], values[11]};
        mesh.vertices.push_back(vertex);
    }
}

struct Faces {
    std::vector<std::uint32_t> offsets{0};
    std::vector<std::uint32_t> indices;
    std::vector<std::uint32_t> uvOffsets{0};
    std::vector<Vec2> texcoords;
};

void readFaces(const Element& element, Body& body, Faces& faces, Work& work) {
    std::optional<std::size_t> list;
    std::optional<std::size_t> uv;
    for (std::size_t i = 0; i < element.properties.size(); ++i) {
        const auto& property = element.properties[i];
        if (property.name == "vertex_indices" || property.name == "vertex_index") {
            require(!list && property.count && property.type < Scalar::f32);
            list = i;
        } else if (property.name == "texcoord" || property.name == "texcoords") {
            require(!uv && property.count);
            uv = i;
        } else if (property.name == "material_index" || property.name == "texnumber") {
            work.notice("notice.models.materials_lost");
        } else {
            work.notice("notice.models.attributes_lost");
        }
    }
    require(list || element.count == 0);
    for (std::size_t row = 0; row < element.count; ++row) {
        work.check();
        for (std::size_t i = 0; i < element.properties.size(); ++i) {
            const auto& property = element.properties[i];
            if (i == *list) {
                const auto count = listCount(property, body, maxPolygon);
                require(count >= 3);
                require(count <= 3 * maxItems - faces.indices.size(), Error::limit);
                for (std::size_t j = 0; j < count; ++j) {
                    const auto index = body.value(property.type);
                    require(index >= 0 && index < static_cast<double>(maxItems));
                    faces.indices.push_back(static_cast<std::uint32_t>(index));
                }
            } else if (i == uv) {
                const auto count = listCount(property, body, 2 * maxPolygon);
                require(count % 2 == 0);
                require(count / 2 <= 3 * maxItems - faces.texcoords.size(), Error::limit);
                for (std::size_t j = 0; j < count / 2; ++j) {
                    faces.texcoords.push_back({body.value(property.type), body.value(property.type)});
                }
            } else {
                discard(property, body);
            }
        }
        const auto corners = faces.indices.size() - faces.offsets.back();
        const auto coordinates = faces.texcoords.size() - faces.uvOffsets.back();
        require(coordinates == 0 || coordinates == corners);
        faces.offsets.push_back(static_cast<std::uint32_t>(faces.indices.size()));
        faces.uvOffsets.push_back(static_cast<std::uint32_t>(faces.texcoords.size()));
    }
}

void addFaces(const Faces& faces, Mesh& mesh, Work& work) {
    const auto originalCount = mesh.vertices.size();
    std::vector<bool> originalNeeded(originalCount);
    for (std::size_t i = 1; i < faces.offsets.size(); ++i) {
        work.check();
        const bool vertexUv = faces.uvOffsets[i] == faces.uvOffsets[i - 1];
        for (auto corner = faces.offsets[i - 1]; corner < faces.offsets[i]; ++corner) {
            const auto index = faces.indices[corner];
            require(index < originalCount);
            if (vertexUv) originalNeeded[index] = true;
        }
    }
    std::map<std::pair<std::uint32_t, Vec2>, std::uint32_t> seams;
    std::array<std::uint32_t, maxPolygon> remapped{};
    for (std::size_t i = 1; i < faces.offsets.size(); ++i) {
        work.check();
        const auto start = faces.offsets[i - 1];
        auto polygon = std::span(faces.indices).subspan(start, faces.offsets[i] - start);
        const auto uvStart = faces.uvOffsets[i - 1];
        if (uvStart != faces.uvOffsets[i]) {
            for (std::size_t j = 0; j < polygon.size(); ++j) {
                const auto index = polygon[j];
                const auto& uv = faces.texcoords[uvStart + j];
                if (!originalNeeded[index] || mesh.vertices[index].texcoord == uv) {
                    mesh.vertices[index].texcoord = uv;
                    originalNeeded[index] = true;
                    remapped[j] = index;
                    continue;
                }
                const auto key = std::pair{index, uv};
                const auto found = seams.find(key);
                if (found != seams.end()) {
                    remapped[j] = found->second;
                } else {
                    auto vertex = mesh.vertices[index];
                    vertex.texcoord = uv;
                    const auto duplicate = append(mesh.vertices, vertex);
                    seams.emplace(key, duplicate);
                    remapped[j] = duplicate;
                }
            }
            polygon = std::span(remapped).first(polygon.size());
        }
        triangulate(mesh, polygon, {}, work);
    }
}

struct Layout {
    bool normal = false;
    bool uv = false;
    bool color = false;
    bool missingNormal = false;
    bool missingUv = false;
    bool missingColor = false;
};

void writeHeader(std::ostream& out, const Mesh& mesh, Encoding form, const Layout& layout) {
    emit(out, "ply\nformat ");
    emit(out, form == Encoding::text ? "ascii" : form == Encoding::little ? "binary_little_endian" : "binary_big_endian");
    emit(out, " 1.0\n");
    putMetadata(out, mesh, "comment ");
    emit(out, "element vertex ");
    putIndex(out, static_cast<std::uint32_t>(mesh.vertices.size()));
    emit(out, "\nproperty double x\nproperty double y\nproperty double z\n");
    if (layout.normal) emit(out, "property double nx\nproperty double ny\nproperty double nz\n");
    if (layout.uv) emit(out, "property double u\nproperty double v\n");
    if (layout.color) emit(out, "property uchar red\nproperty uchar green\nproperty uchar blue\nproperty uchar alpha\n");
    if (layout.normal && layout.missingNormal) emit(out, "property uchar mt_has_normal\n");
    if (layout.uv && layout.missingUv) emit(out, "property uchar mt_has_uv\n");
    if (layout.color && layout.missingColor) emit(out, "property uchar mt_has_color\n");
    emit(out, "element face ");
    putIndex(out, static_cast<std::uint32_t>(mesh.triangles.size()));
    emit(out, "\nproperty list uchar uint vertex_indices\nend_header\n");
}

class PlyWriter {
public:
    PlyWriter(std::ostream& out, Encoding form, Work& work) : out_(out), form_(form), work_(work) {}

    void vertex(const Vertex& value, const Layout& layout) {
        reals(value.position);
        if (layout.normal) reals(value.normal.value_or(Vec3{}));
        if (layout.uv) reals(value.texcoord.value_or(Vec2{}));
        if (layout.color) {
            for (double component : value.color.value_or(Color{1, 1, 1, 1})) {
                const auto rounded = std::round(component * 255);
                if (std::abs(rounded - component * 255) > 1e-10) work_.notice("notice.models.colors_quantized");
                integer(static_cast<std::uint8_t>(rounded));
            }
        }
        if (layout.normal && layout.missingNormal) integer(static_cast<std::uint8_t>(value.normal.has_value()));
        if (layout.uv && layout.missingUv) integer(static_cast<std::uint8_t>(value.texcoord.has_value()));
        if (layout.color && layout.missingColor) integer(static_cast<std::uint8_t>(value.color.has_value()));
        finish();
    }

    void triangle(const Triangle& value) {
        integer(std::uint8_t{3});
        for (auto index : value.vertices) integer(index);
        finish();
    }

private:
    void separate() {
        if (!first_) emit(out_, " ");
        first_ = false;
    }

    void finish() {
        if (form_ == Encoding::text) emit(out_, "\n");
        first_ = true;
    }

    template<class UInt>
    void integer(UInt value) {
        if (form_ == Encoding::text) {
            separate();
            putIndex(out_, value);
        } else putBinary(out_, value, form_ == Encoding::big);
    }

    template<std::size_t Size>
    void reals(const std::array<double, Size>& values) {
        for (const auto value : values) {
            if (form_ == Encoding::text) {
                separate();
                putNumber(out_, value);
            } else putBinary(out_, std::bit_cast<std::uint64_t>(value), form_ == Encoding::big);
        }
    }

    std::ostream& out_;
    Encoding form_;
    Work& work_;
    bool first_ = true;
};

}

Mesh readPly(Format format, std::string_view input, Work& work) {
    Mesh mesh;
    const auto schema = header(input, mesh, work);
    require(format == Format::ply || schema.encoding == encoding(format));
    Body body(input, schema.encoding, work);
    Faces faces;
    for (const auto& element : schema.elements) {
        if (element.name == "vertex") readVertices(element, body, mesh, work);
        else if (element.name == "face") readFaces(element, body, faces, work);
        else {
            work.notice("notice.models.geometry_lost");
            for (std::size_t i = 0; i < element.count; ++i) {
                work.check();
                for (const auto& property : element.properties) discard(property, body);
            }
        }
    }
    body.finish();
    addFaces(faces, mesh, work);
    return mesh;
}

void writePly(Format format, const Mesh& mesh, std::ostream& out, Work& work) {
    lostGroups(mesh, work);
    lostMaterials(mesh, work);
    Layout layout;
    for (const auto& value : mesh.vertices) {
        work.check();
        layout.normal |= value.normal.has_value();
        layout.uv |= value.texcoord.has_value();
        layout.color |= value.color.has_value();
        layout.missingNormal |= !value.normal;
        layout.missingUv |= !value.texcoord;
        layout.missingColor |= !value.color;
    }
    const auto form = encoding(format);
    writeHeader(out, mesh, form, layout);
    PlyWriter writer(out, form, work);
    for (const auto& value : mesh.vertices) {
        work.check();
        writer.vertex(value, layout);
    }
    for (const auto& triangle : mesh.triangles) {
        work.check();
        writer.triangle(triangle);
    }
}

}
