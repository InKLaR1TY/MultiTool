#include "three_mf.h"

#include <map>
#include <unordered_map>

namespace mt::models::detail {
namespace {

constexpr std::string_view contentTypes =
    "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
    "<Types xmlns=\"http://schemas.openxmlformats.org/package/2006/content-types\">"
    "<Default Extension=\"rels\" ContentType=\"application/vnd.openxmlformats-package.relationships+xml\"/>"
    "<Default Extension=\"model\" ContentType=\"application/vnd.ms-package.3dmanufacturing-3dmodel+xml\"/>"
    "</Types>";

constexpr std::string_view relationships =
    "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
    "<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">"
    "<Relationship Target=\"/3D/3dmodel.model\" Id=\"rel0\" "
    "Type=\"http://schemas.microsoft.com/3dmanufacturing/2013/01/3dmodel\"/>"
    "</Relationships>";

void addNumber(std::string& out, double value) {
    std::array<char, 64> text{};
    const auto converted = std::to_chars(text.data(), text.data() + text.size(), value);
    require(converted.ec == std::errc{});
    out.append(text.data(), converted.ptr);
}

void addEscaped(std::string& out, std::string_view text) {
    for (const auto ch : text) {
        switch (ch) {
        case '&': out += "&amp;"; break;
        case '<': out += "&lt;"; break;
        case '>': out += "&gt;"; break;
        case '"': out += "&quot;"; break;
        default: out += ch;
        }
    }
}

void addAttribute(std::string& out, std::string_view name, std::uint64_t value) {
    out += ' ';
    out += name;
    out += "=\"";
    out += std::to_string(value);
    out += '"';
}

std::string colorText(const Color& color) {
    constexpr std::string_view digits = "0123456789ABCDEF";
    std::string text = "#";
    for (const auto channel : color) {
        const auto value = static_cast<unsigned>(std::lround(std::clamp(channel, 0.0, 1.0) * 255));
        text += digits[value >> 4];
        text += digits[value & 15];
    }
    return text;
}

Vec3 upright(const Vec3& p, UpAxis axis) {
    switch (axis) {
    case UpAxis::y: return {p[0], -p[2], p[1]};
    case UpAxis::x: return {p[1], p[2], p[0]};
    case UpAxis::unknown: case UpAxis::z: break;
    }
    return p;
}

bool degenerate(const Triangle& triangle) {
    const auto& v = triangle.vertices;
    return v[0] == v[1] || v[1] == v[2] || v[0] == v[2];
}

void writeObject(std::string& model, const Mesh& mesh, std::uint32_t id, std::optional<std::uint32_t> group,
                 const std::vector<std::uint32_t>& triangles, Work& work) {
    model += "<object";
    addAttribute(model, "id", id);
    model += " type=\"model\"";
    if (group) {
        model += " name=\"";
        addEscaped(model, mesh.groups[*group]);
        model += '"';
    }
    std::optional<std::uint32_t> fallback;
    bool plain = false;
    for (const auto position : triangles) {
        const auto& material = mesh.triangles[position].material;
        if (!material) plain = true;
        else if (!fallback) fallback = material;
    }
    if (fallback) {
        if (plain) work.notice("notice.models.materials_lost");
        model += " pid=\"1\"";
        addAttribute(model, "pindex", *fallback);
    }
    model += "><mesh><vertices>";
    std::unordered_map<std::uint32_t, std::uint32_t> remap;
    std::vector<std::uint32_t> order;
    for (const auto position : triangles) {
        for (const auto vertex : mesh.triangles[position].vertices) {
            if (remap.try_emplace(vertex, static_cast<std::uint32_t>(order.size())).second) order.push_back(vertex);
        }
    }
    std::size_t done = 0;
    for (const auto vertex : order) {
        if ((++done & 4095) == 0) {
            work.check();
            require(model.size() <= maxBytes, Error::limit);
        }
        const auto position = upright(mesh.vertices[vertex].position, mesh.upAxis);
        model += "<vertex x=\"";
        addNumber(model, position[0]);
        model += "\" y=\"";
        addNumber(model, position[1]);
        model += "\" z=\"";
        addNumber(model, position[2]);
        model += "\"/>";
    }
    model += "</vertices><triangles>";
    for (const auto position : triangles) {
        if ((++done & 4095) == 0) {
            work.check();
            require(model.size() <= maxBytes, Error::limit);
        }
        const auto& triangle = mesh.triangles[position];
        model += "<triangle";
        addAttribute(model, "v1", remap.at(triangle.vertices[0]));
        addAttribute(model, "v2", remap.at(triangle.vertices[1]));
        addAttribute(model, "v3", remap.at(triangle.vertices[2]));
        if (triangle.material && triangle.material != fallback) addAttribute(model, "p1", *triangle.material);
        model += "/>";
    }
    model += "</triangles></mesh></object>";
}

}

void writeThreeMf(const Mesh& mesh, std::ostream& out, Work& work) {
    std::size_t done = 0;
    for (const auto& vertex : mesh.vertices) {
        if ((++done & 4095) == 0) work.check();
        if (vertex.texcoord || vertex.color) work.notice("notice.models.attributes_lost");
        if (vertex.normal) work.notice("notice.models.normals_changed");
    }
    std::map<std::optional<std::uint32_t>, std::vector<std::uint32_t>> buckets;
    for (std::size_t i = 0; i < mesh.triangles.size(); ++i) {
        if ((++done & 4095) == 0) work.check();
        if (degenerate(mesh.triangles[i])) {
            work.notice("notice.models.geometry_lost");
            continue;
        }
        buckets[mesh.triangles[i].group].push_back(static_cast<std::uint32_t>(i));
    }
    require(!buckets.empty(), Error::empty);
    std::string model = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<model unit=\"";
    model += unitName(mesh.unit);
    model += "\" xml:lang=\"en-US\" xmlns=\"";
    model += coreNamespace;
    model += "\"><resources>";
    if (!mesh.materials.empty()) {
        model += "<basematerials id=\"1\">";
        for (const auto& material : mesh.materials) {
            model += "<base name=\"";
            addEscaped(model, material.name);
            model += "\" displaycolor=\"";
            model += colorText(material.baseColor);
            model += "\"/>";
        }
        model += "</basematerials>";
    }
    std::uint32_t id = 2;
    for (const auto& [group, triangles] : buckets) {
        writeObject(model, mesh, id++, group, triangles, work);
        require(model.size() <= maxBytes, Error::limit);
    }
    model += "</resources><build>";
    for (std::uint32_t item = 2; item < id; ++item) {
        model += "<item";
        addAttribute(model, "objectid", item);
        model += "/>";
    }
    model += "</build></model>";
    work.check();
    formats::MemorySink sink(maxBytes);
    formats::ZipWriter zip(sink);
    formats::ZipAddOptions options;
    options.stop = work.stop;
    checked(zip.add("[Content_Types].xml", formats::asBytes(contentTypes), options), Error::io);
    checked(zip.add("_rels/.rels", formats::asBytes(relationships), options), Error::io);
    checked(zip.add(defaultModelPath, formats::asBytes(model), options), Error::io);
    checked(zip.finish(), Error::io);
    emit(out, formats::asText(sink.bytes()));
}

}
