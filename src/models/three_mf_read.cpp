#include "three_mf.h"

#include <map>
#include <set>

namespace mt::models::detail {
namespace {

using Key = std::pair<std::string, std::uint32_t>;

constexpr std::size_t maxDepth = 32;
constexpr std::size_t maxParts = 4096;

struct Face {
    std::array<std::uint32_t, 3> vertices{};
    std::optional<std::uint32_t> material;
};

struct Component {
    Key object;
    Transform transform = identity;
};

struct Object {
    std::string name;
    std::vector<Vec3> vertices;
    std::vector<Face> faces;
    std::vector<Component> components;
    std::optional<std::uint32_t> pid;
    std::uint32_t pindex = 0;
    std::optional<std::uint32_t> material;
};

struct Reader {
    const formats::ZipReader& archive;
    Work& work;
    Mesh mesh;
    std::map<Key, Object> objects;
    std::map<Key, std::vector<std::uint32_t>> materials;
    std::vector<Component> build;
    std::map<std::string, std::uint32_t, std::less<>> groups;
    std::size_t instances = 0;
    std::size_t elements = 0;
    double scale = 1;
};

std::string_view attribute(const formats::XmlReader& xml, std::string_view name) {
    const auto value = xml.attribute(name);
    require(value.has_value());
    return trim(*value);
}

std::uint32_t index(std::string_view text) {
    return number<std::uint32_t>(trim(text));
}

std::optional<std::uint32_t> optionalIndex(const formats::XmlReader& xml, std::string_view name) {
    const auto value = xml.attribute(name);
    if (!value) return std::nullopt;
    return index(*value);
}

std::string safeName(std::string_view name) {
    name = trim(name);
    try {
        validateName(name);
        return std::string(name);
    } catch (Error) {
        return {};
    }
}

Color displayColor(std::string_view text) {
    text = trim(text);
    require((text.size() == 7 || text.size() == 9) && text[0] == '#');
    Color color{1, 1, 1, 1};
    for (std::size_t i = 0; i * 2 + 1 < text.size(); ++i) {
        unsigned value = 0;
        const auto part = text.substr(1 + i * 2, 2);
        const auto result = std::from_chars(part.data(), part.data() + part.size(), value, 16);
        require(result.ec == std::errc{} && result.ptr == part.data() + part.size());
        color[i] = value / 255.0;
    }
    return color;
}

void requirements(const formats::XmlReader& xml, Work& work) {
    const auto list = xml.attribute("requiredextensions");
    if (!list) return;
    auto rest = *list;
    for (auto token = take(rest); !token.empty(); token = take(rest)) {
        std::string_view uri;
        for (const auto& item : xml.attributes()) {
            if (item.uri == formats::xmlnsNamespaceUri && item.localName() == token) uri = item.value;
        }
        if (uri.empty()) {
            if (token == "p") uri = productionNamespace;
            else if (token == "m") uri = materialNamespace;
        }
        if (uri == materialNamespace) work.notice("notice.models.materials_lost");
        else require(uri == productionNamespace, Error::unsupported);
    }
}

std::optional<std::uint32_t> material(Reader& reader, const Key& group, std::uint32_t position) {
    const auto found = reader.materials.find(group);
    if (found == reader.materials.end()) {
        reader.work.notice("notice.models.materials_lost");
        return std::nullopt;
    }
    require(position < found->second.size());
    return found->second[position];
}

Key reference(const formats::XmlReader& xml, const std::string& path) {
    const auto part = xml.attribute("path", productionNamespace);
    return {part ? partName(*part) : path, index(attribute(xml, "objectid"))};
}

Transform transformOf(const formats::XmlReader& xml) {
    const auto text = xml.attribute("transform");
    return text ? parseTransform(*text) : identity;
}

void readModelElement(Reader& reader, const formats::XmlReader& xml, bool root) {
    if (!root) return;
    requirements(xml, reader.work);
    const auto unit = xml.attribute("unit");
    if (!unit) {
        reader.mesh.unit = Unit::millimeter;
        return;
    }
    const auto found = unitFromName(trim(*unit), reader.scale);
    require(found.has_value());
    reader.mesh.unit = *found;
}

Object* readObject(Reader& reader, const formats::XmlReader& xml, const std::string& path) {
    const auto [found, inserted] = reader.objects.try_emplace(Key{path, index(attribute(xml, "id"))});
    require(inserted);
    auto& object = found->second;
    object.name = safeName(xml.attribute("name").value_or(std::string_view{}));
    object.pid = optionalIndex(xml, "pid");
    object.pindex = optionalIndex(xml, "pindex").value_or(0);
    if (object.pid) object.material = material(reader, {path, *object.pid}, object.pindex);
    return &object;
}

void readTriangle(Reader& reader, const formats::XmlReader& xml, const std::string& path, Object& object) {
    Face face;
    face.vertices = {index(attribute(xml, "v1")), index(attribute(xml, "v2")), index(attribute(xml, "v3"))};
    for (const auto vertex : face.vertices) require(vertex < object.vertices.size());
    const auto p1 = optionalIndex(xml, "p1");
    const auto p2 = optionalIndex(xml, "p2");
    const auto p3 = optionalIndex(xml, "p3");
    if ((p2 && p2 != p1) || (p3 && p3 != p1)) reader.work.notice("notice.models.materials_lost");
    const auto& v = face.vertices;
    if (v[0] == v[1] || v[1] == v[2] || v[0] == v[2]) {
        reader.work.notice("notice.models.geometry_lost");
        return;
    }
    const auto pid = optionalIndex(xml, "pid");
    if (const auto group = pid ? pid : object.pid) {
        face.material = material(reader, {path, *group}, p1.value_or(object.pindex));
    } else {
        face.material = object.material;
    }
    require(object.faces.size() < maxItems, Error::limit);
    object.faces.push_back(face);
}

void parsePart(Reader& reader, const std::string& path, bool root) {
    const auto* entry = findEntry(reader.archive, path);
    require(entry != nullptr, root ? Error::invalid : Error::reference);
    require(entry->readable(), Error::unsupported);
    auto source = unwrap(reader.archive.openEntry(*entry, reader.work.stop));
    formats::XmlOptions options;
    options.stop = reader.work.stop;
    formats::XmlReader xml(*source, options);
    Object* object = nullptr;
    std::optional<Key> basematerials;
    bool model = false;
    bool build = false;
    for (;;) {
        const auto event = unwrap(xml.next());
        if (event == formats::XmlEvent::EndDocument) break;
        if (event == formats::XmlEvent::EndElement) {
            const auto name = xml.localName();
            if (name == "object") object = nullptr;
            else if (name == "basematerials") basematerials.reset();
            else if (name == "build") build = false;
            continue;
        }
        if (event != formats::XmlEvent::StartElement) continue;
        if ((++reader.elements & 4095) == 0) reader.work.check();
        if (xml.namespaceUri() != coreNamespace) {
            require(model);
            checked(xml.skipElement());
            continue;
        }
        const auto name = xml.localName();
        if (!model) {
            require(name == "model");
            model = true;
            readModelElement(reader, xml, root);
        } else if (name == "object") {
            object = readObject(reader, xml, path);
        } else if (name == "vertex") {
            require(object != nullptr);
            require(object->vertices.size() < maxVertices, Error::limit);
            object->vertices.push_back({number<double>(attribute(xml, "x")), number<double>(attribute(xml, "y")),
                number<double>(attribute(xml, "z"))});
        } else if (name == "triangle") {
            require(object != nullptr);
            readTriangle(reader, xml, path, *object);
        } else if (name == "component") {
            require(object != nullptr && object->components.size() < maxItems, Error::limit);
            object->components.push_back({reference(xml, path), transformOf(xml)});
        } else if (name == "build") {
            build = true;
        } else if (name == "item") {
            require(build);
            if (!root) continue;
            require(reader.build.size() < maxItems, Error::limit);
            reader.build.push_back({reference(xml, path), transformOf(xml)});
        } else if (name == "basematerials") {
            const Key key{path, index(attribute(xml, "id"))};
            require(reader.materials.try_emplace(key).second);
            basematerials = key;
        } else if (name == "base") {
            require(basematerials.has_value());
            Material item;
            item.name = safeName(xml.attribute("name").value_or(std::string_view{}));
            if (item.name.empty()) item.name = "material_" + std::to_string(reader.mesh.materials.size());
            item.baseColor = displayColor(attribute(xml, "displaycolor"));
            const auto position = append(reader.mesh.materials, std::move(item), maxNames);
            reader.materials[*basematerials].push_back(position);
        }
    }
    require(model);
}

std::string rootPart(const formats::ZipReader& archive, Work& work) {
    if (const auto* rels = findEntry(archive, "_rels/.rels")) {
        const auto bytes = unwrap(archive.read(*rels, std::uint64_t{1} << 20, work.stop));
        const auto tree = unwrap(formats::parseXml(formats::ByteView(bytes)));
        const auto* list = tree.localName() == "Relationships" ? &tree : tree.child("Relationships");
        if (list) {
            for (const auto& node : list->children) {
                if (node.kind != formats::XmlNode::Kind::Element || node.localName() != "Relationship") continue;
                if (node.attribute("Type") != modelRelationship) continue;
                if (const auto target = node.attribute("Target")) return partName(trim(*target));
            }
        }
    }
    require(findEntry(archive, defaultModelPath) != nullptr);
    return std::string(defaultModelPath);
}

std::uint32_t groupIndex(Reader& reader, const std::string& name) {
    if (const auto found = reader.groups.find(name); found != reader.groups.end()) return found->second;
    const auto position = append(reader.mesh.groups, name, maxNames);
    reader.groups.emplace(name, position);
    return position;
}

void place(Reader& reader, const Key& key, const Transform& transform, std::optional<std::uint32_t> group,
           std::size_t depth) {
    require(depth < maxDepth && ++reader.instances <= maxItems, Error::limit);
    reader.work.check();
    const auto found = reader.objects.find(key);
    require(found != reader.objects.end());
    const auto& object = found->second;
    if (!group && !object.name.empty()) group = groupIndex(reader, object.name);
    const auto base = reader.mesh.vertices.size();
    for (const auto& position : object.vertices) {
        Vertex vertex;
        vertex.position = apply(transform, position);
        for (auto& value : vertex.position) value *= reader.scale;
        require(finite(vertex.position), Error::limit);
        append(reader.mesh.vertices, std::move(vertex), maxVertices);
    }
    const bool mirrored = determinant(transform) < 0;
    for (const auto& face : object.faces) {
        Triangle triangle;
        for (std::size_t i = 0; i < 3; ++i) triangle.vertices[i] = static_cast<std::uint32_t>(base + face.vertices[i]);
        if (mirrored) std::swap(triangle.vertices[1], triangle.vertices[2]);
        triangle.group = group;
        triangle.material = face.material;
        append(reader.mesh.triangles, triangle);
    }
    for (const auto& component : object.components) {
        place(reader, component.object, combine(component.transform, transform), group, depth + 1);
    }
}

}

Mesh readThreeMf(std::string_view input, Work& work) {
    const auto view = formats::asBytes(input);
    const auto archive = unwrap(formats::ZipReader::open(formats::Bytes(view.begin(), view.end())));
    Reader reader{archive, work};
    const auto root = rootPart(archive, work);
    std::set<std::string, std::less<>> parsed{root};
    parsePart(reader, root, true);
    for (;;) {
        std::set<std::string, std::less<>> wanted;
        for (const auto& entry : reader.objects) {
            for (const auto& component : entry.second.components) {
                if (!parsed.contains(component.object.first)) wanted.insert(component.object.first);
            }
        }
        for (const auto& item : reader.build) {
            if (!parsed.contains(item.object.first)) wanted.insert(item.object.first);
        }
        if (wanted.empty()) break;
        for (const auto& path : wanted) {
            require(parsed.size() < maxParts, Error::limit);
            parsed.insert(path);
            parsePart(reader, path, false);
        }
    }
    require(!reader.build.empty(), Error::empty);
    for (const auto& item : reader.build) place(reader, item.object, item.transform, std::nullopt, 0);
    reader.mesh.upAxis = UpAxis::z;
    return std::move(reader.mesh);
}

}
