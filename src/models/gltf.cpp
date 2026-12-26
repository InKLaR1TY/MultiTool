#include "detail.h"
#include "shared/json.h"

#include <map>

namespace mt::models::detail {
namespace {

constexpr std::size_t maxJson = 8 * 1024 * 1024;
constexpr std::size_t maxObjects = 65'536;
constexpr std::size_t maxPrimitives = 16'384;
constexpr std::size_t maxNodeDepth = 64;
constexpr std::uint32_t jsonChunk = 0x4e4f534a;
constexpr std::uint32_t binChunk = 0x004e4942;
constexpr std::uint32_t glbMagic = 0x46546c67;
constexpr std::string_view alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

std::uint32_t u32(std::string_view& input) {
    return binaryUnsigned<std::uint32_t>(bytes(input, 4));
}

struct Chunks {
    std::string_view json;
    std::optional<std::string_view> binary;
};

Chunks split(Format format, std::string_view input, Work& work) {
    if (format == Format::gltf) return {input, {}};
    require(u32(input) == glbMagic);
    require(u32(input) == 2, Error::unsupported);
    const auto length = u32(input);
    require(length == input.size() + 12);
    const auto jsonSize = u32(input);
    require(jsonSize % 4 == 0 && u32(input) == jsonChunk);
    Chunks result{bytes(input, jsonSize), {}};
    bool second = true;
    while (!input.empty()) {
        work.check();
        const auto size = u32(input);
        require(size % 4 == 0);
        const auto type = u32(input);
        const auto payload = bytes(input, size);
        require(type != jsonChunk);
        if (type == binChunk) {
            require(second);
            result.binary = payload;
        }
        second = false;
    }
    return result;
}

Json document(std::string_view data, Work& work) {
    require(data.size() <= maxJson, Error::limit);
    struct Container { char kind; std::size_t fields = 0; };
    std::vector<Container> stack;
    bool quoted = false;
    bool escaped = false;
    std::size_t containers = 0;
    for (std::size_t i = 0; i < data.size(); ++i) {
        if ((i & 4095) == 0) work.check();
        const auto ch = data[i];
        if (quoted) {
            if (escaped) escaped = false;
            else if (ch == '\\') escaped = true;
            else if (ch == '"') quoted = false;
        } else if (ch == '"') {
            quoted = true;
        } else if (ch == '{' || ch == '[') {
            require(stack.size() < maxNodeDepth && ++containers <= maxObjects * 4, Error::limit);
            stack.push_back({ch});
        } else if (ch == '}' || ch == ']') {
            require(!stack.empty() && stack.back().kind == (ch == '}' ? '{' : '['));
            stack.pop_back();
        } else if (ch == ':' && !stack.empty() && stack.back().kind == '{') {
            require(++stack.back().fields <= 128, Error::limit);
        } else if (ch == ',' && !stack.empty() && stack.back().kind == '[') {
            require(++stack.back().fields < maxItems, Error::limit);
        }
    }
    require(!quoted && stack.empty());
    auto result = parseJson(data);
    work.check();
    require(result && result->isObject());
    return std::move(*result);
}

std::size_t natural(const Json& value) {
    require(value.isInt() && value.asInt() >= 0);
    return static_cast<std::size_t>(value.asInt());
}

std::size_t integer(const Json& object, std::string_view key, std::size_t fallback) {
    const auto* value = object.find(key);
    return value ? natural(*value) : fallback;
}

const Json::Array& array(const Json& object, std::string_view key, std::size_t limit = maxObjects) {
    const auto& value = object[key];
    require(value.isArray() || !object.find(key));
    require(value.asArray().size() <= limit, Error::limit);
    return value.asArray();
}

std::string_view string(const Json& object, std::string_view key) {
    const auto& value = object[key];
    require(value.isString() || !object.find(key));
    return value.asString();
}

template<std::size_t Size>
std::array<double, Size> vector(const Json& value) {
    require(value.isArray() && value.asArray().size() == Size);
    std::array<double, Size> result{};
    for (std::size_t i = 0; i < Size; ++i) {
        const auto& component = value.asArray()[i];
        require(component.isNumber());
        result[i] = component.asDouble();
    }
    require(finite(result));
    return result;
}

std::string base64(std::string_view data, std::size_t expected, Work& work) {
    const auto comma = data.find(',');
    require(comma != data.npos);
    const auto kind = data.substr(0, comma);
    require(kind == "data:application/octet-stream;base64" || kind == "data:application/gltf-buffer;base64" ||
        kind == "data:;base64", Error::unsupported);
    data.remove_prefix(comma + 1);
    require(data.size() == ((expected + 2) / 3) * 4);
    const auto padding = (3 - expected % 3) % 3;
    std::string result;
    result.reserve(expected);
    for (std::size_t i = 0; i < data.size(); i += 4) {
        if ((i & 4095) == 0) work.check();
        std::uint32_t value = 0;
        for (std::size_t j = 0; j < 4; ++j) {
            value <<= 6;
            if (i + j >= data.size() - padding) require(data[i + j] == '=');
            else {
                const auto index = alphabet.find(data[i + j]);
                require(index != alphabet.npos);
                value |= static_cast<std::uint32_t>(index);
            }
        }
        const auto count = (std::min)(std::size_t{3}, expected - result.size());
        require(count == 3 || (value & (count == 1 ? 0xffff : 0xff)) == 0);
        for (std::size_t j = 0; j < count; ++j) result += static_cast<char>(value >> (16 - 8 * j));
    }
    return result;
}

struct Buffer {
    std::string owned;
    std::optional<std::string_view> borrowed;
    std::size_t length = 0;

    std::string_view data() const {
        return borrowed.value_or(std::string_view(owned)).substr(0, length);
    }
};

std::vector<Buffer> readBuffers(const Json& root, const Chunks& chunks, const ReadOptions& options, Work& work) {
    std::vector<Buffer> results;
    std::size_t total = 0;
    for (const auto& entry : array(root, "buffers", 128)) {
        work.check();
        require(entry.isObject());
        const auto length = natural(entry["byteLength"]);
        require(length > 0);
        require(length <= maxBytes - total, Error::limit);
        total += length;
        Buffer buffer;
        buffer.length = length;
        if (!entry.find("uri")) {
            require(results.empty() && chunks.binary && chunks.binary->size() >= length &&
                chunks.binary->size() - length <= 3);
            require(std::ranges::all_of(chunks.binary->substr(length), [](char ch) { return ch == 0; }));
            buffer.borrowed = chunks.binary;
        } else {
            const auto uri = string(entry, "uri");
            require(!uri.empty());
            if (uri.starts_with("data:")) buffer.owned = base64(uri, length, work);
            else {
                auto side = loadSide(options.sourceDirectory, uri, true, work);
                require(side && side->size() >= length);
                buffer.owned = std::move(*side);
            }
        }
        results.push_back(std::move(buffer));
    }
    return results;
}

struct View {
    std::string_view data;
    std::size_t stride;
    std::size_t offset;
};

std::vector<View> readViews(const Json& root, const std::vector<Buffer>& buffers, Work& work) {
    std::vector<View> results;
    for (const auto& entry : array(root, "bufferViews")) {
        work.check();
        require(entry.isObject());
        require(!entry["extensions"].find("EXT_meshopt_compression"), Error::unsupported);
        const auto buffer = natural(entry["buffer"]);
        require(buffer < buffers.size());
        const auto offset = integer(entry, "byteOffset", 0);
        const auto length = natural(entry["byteLength"]);
        const auto stride = integer(entry, "byteStride", 0);
        require((!entry.find("byteStride") || (stride >= 4 && stride <= 252 && stride % 4 == 0)) && length > 0);
        const auto contents = buffers[buffer].data();
        require(offset <= contents.size() && length <= contents.size() - offset);
        results.push_back({contents.substr(offset, length), stride, offset});
    }
    return results;
}

std::size_t componentSize(std::size_t type) {
    switch (type) {
    case 5120: case 5121: return 1;
    case 5122: case 5123: return 2;
    case 5125: case 5126: return 4;
    default: throw Error::unsupported;
    }
}

double readComponent(std::string_view data, std::size_t type, bool normalized) {
    switch (type) {
    case 5120: {
        const auto value = std::bit_cast<std::int8_t>(binaryUnsigned<std::uint8_t>(data));
        return normalized ? (std::max)(-1.0, value / 127.0) : value;
    }
    case 5121: {
        const auto value = binaryUnsigned<std::uint8_t>(data);
        return normalized ? value / 255.0 : value;
    }
    case 5122: {
        const auto value = std::bit_cast<std::int16_t>(binaryUnsigned<std::uint16_t>(data));
        return normalized ? (std::max)(-1.0, value / 32767.0) : value;
    }
    case 5123: {
        const auto value = binaryUnsigned<std::uint16_t>(data);
        return normalized ? value / 65535.0 : value;
    }
    case 5125: return binaryUnsigned<std::uint32_t>(data);
    case 5126: return std::bit_cast<float>(binaryUnsigned<std::uint32_t>(data));
    default: throw Error::unsupported;
    }
}

struct Sparse {
    std::string_view indices;
    std::string_view values;
    std::size_t indexType;
    std::size_t indexSize;

    std::size_t index(std::size_t row) const {
        return static_cast<std::size_t>(readComponent(indices.substr(row * indexSize), indexType, false));
    }

    std::optional<std::size_t> find(std::size_t vertex) const {
        std::size_t first = 0;
        std::size_t last = indices.size() / indexSize;
        while (first < last) {
            const auto middle = first + (last - first) / 2;
            if (index(middle) < vertex) first = middle + 1;
            else last = middle;
        }
        if (first < indices.size() / indexSize && index(first) == vertex) return first;
        return std::nullopt;
    }
};

struct Accessor {
    std::string_view data;
    std::size_t count;
    std::size_t type;
    std::size_t components;
    bool matrix;
    std::size_t stride;
    bool normalized;
    std::optional<Sparse> sparse;

    template<std::size_t Size>
    std::array<double, Size> at(std::size_t row) const {
        require(row < count && Size == components);
        const auto width = componentSize(type);
        auto contents = data.empty() ? std::string_view{} : data.substr(row * stride);
        if (sparse) {
            if (auto found = sparse->find(row)) contents = sparse->values.substr(*found * width * Size);
        }
        std::array<double, Size> result{};
        if (!contents.empty()) {
            for (std::size_t i = 0; i < Size; ++i) result[i] = readComponent(contents.substr(i * width), type, normalized);
        }
        require(finite(result));
        return result;
    }
};

std::string_view accessorBytes(const View& view, std::size_t offset, std::size_t length, std::size_t alignment) {
    require(offset <= view.data.size() && length <= view.data.size() - offset &&
        offset % alignment == 0 && (view.offset + offset) % alignment == 0);
    return view.data.substr(offset, length);
}

const View& viewAt(const Json& entry, const std::vector<View>& views) {
    require(entry.isObject());
    const auto index = natural(entry["bufferView"]);
    require(index < views.size());
    return views[index];
}

Sparse readSparse(const Json& entry, const std::vector<View>& views, std::size_t rows,
                  std::size_t itemSize, std::size_t alignment) {
    require(entry.isObject());
    const auto count = natural(entry["count"]);
    require(count > 0 && count <= rows);
    const auto& indices = entry["indices"];
    const auto& values = entry["values"];
    const auto type = natural(indices["componentType"]);
    require(type == 5121 || type == 5123 || type == 5125);
    const auto width = componentSize(type);
    const auto& indexView = viewAt(indices, views);
    const auto& valueView = viewAt(values, views);
    require(indexView.stride == 0 && valueView.stride == 0);
    return {
        accessorBytes(indexView, integer(indices, "byteOffset", 0), count * width, width),
        accessorBytes(valueView, integer(values, "byteOffset", 0), count * itemSize, alignment),
        type, width
    };
}

std::size_t arity(std::string_view shape) {
    if (shape == "SCALAR") return 1;
    if (shape == "VEC2") return 2;
    if (shape == "VEC3") return 3;
    if (shape == "VEC4" || shape == "MAT2") return 4;
    if (shape == "MAT3") return 9;
    if (shape == "MAT4") return 16;
    throw Error::unsupported;
}

std::size_t elementWidth(std::string_view type, std::size_t components, std::size_t width) {
    if (!type.starts_with("MAT")) return components * width;
    const auto columns = static_cast<std::size_t>(type.back() - '0');
    return columns * ((columns * width + 3) & ~std::size_t{3});
}

std::vector<Accessor> readAccessors(const Json& root, const std::vector<View>& views, Work& work) {
    std::vector<Accessor> result;
    std::size_t sparseRows = 0;
    for (const auto& entry : array(root, "accessors")) {
        work.check();
        require(entry.isObject());
        const auto count = natural(entry["count"]);
        const auto type = natural(entry["componentType"]);
        const auto shape = string(entry, "type");
        const auto components = arity(shape);
        require(count > 0 && count <= 3 * maxItems, Error::limit);
        const auto width = componentSize(type);
        const auto size = elementWidth(shape, components, width);
        const auto& normalized = entry["normalized"];
        require(!entry.find("normalized") || normalized.isBool());
        require(!normalized.asBool() || type < 5125);
        Accessor accessor{{}, count, type, components, shape.starts_with("MAT"), size, normalized.asBool(), {}};
        const auto offset = integer(entry, "byteOffset", 0);
        if (entry.find("bufferView")) {
            const auto& view = viewAt(entry, views);
            accessor.stride = view.stride == 0 ? size : view.stride;
            require(accessor.stride >= size && accessor.stride % width == 0);
            accessor.data = accessorBytes(view, offset, (count - 1) * accessor.stride + size, width);
        } else {
            require(offset == 0);
        }
        if (const auto* sparse = entry.find("sparse")) {
            accessor.sparse = readSparse(*sparse, views, count, size, width);
            const auto rows = accessor.sparse->indices.size() / accessor.sparse->indexSize;
            require(rows <= 3 * maxItems - sparseRows, Error::limit);
            sparseRows += rows;
            std::size_t previous = 0;
            for (std::size_t i = 0; i < rows; ++i) {
                if ((i & 4095) == 0) work.check();
                const auto index = accessor.sparse->index(i);
                require(index < count && (i == 0 || previous < index));
                previous = index;
            }
        }
        result.push_back(accessor);
    }
    return result;
}

using Matrix = std::array<double, 16>;
constexpr Matrix identity{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};

Matrix multiply(const Matrix& a, const Matrix& b) {
    Matrix result{};
    for (std::size_t col = 0; col < 4; ++col) {
        for (std::size_t row = 0; row < 4; ++row) {
            for (std::size_t i = 0; i < 4; ++i) result[col * 4 + row] += a[i * 4 + row] * b[col * 4 + i];
        }
    }
    require(finite(result));
    return result;
}

Matrix localMatrix(const Json& node) {
    const auto* translation = node.find("translation");
    const auto* rotation = node.find("rotation");
    const auto* scale = node.find("scale");
    if (const auto* matrix = node.find("matrix")) {
        require(!translation && !rotation && !scale);
        const auto result = vector<16>(*matrix);
        require(result[3] == 0 && result[7] == 0 && result[11] == 0 && result[15] == 1);
        return result;
    }
    Matrix result = identity;
    if (rotation) {
        const auto r = vector<4>(*rotation);
        const auto length = std::hypot(std::hypot(r[0], r[1]), std::hypot(r[2], r[3]));
        require(std::isfinite(length) && length > 0);
        const auto x = r[0] / length;
        const auto y = r[1] / length;
        const auto z = r[2] / length;
        const auto w = r[3] / length;
        result = {1 - 2 * (y * y + z * z), 2 * (x * y + z * w), 2 * (x * z - y * w), 0,
            2 * (x * y - z * w), 1 - 2 * (x * x + z * z), 2 * (y * z + x * w), 0,
            2 * (x * z + y * w), 2 * (y * z - x * w), 1 - 2 * (x * x + y * y), 0,
            0, 0, 0, 1};
    }
    if (scale) {
        const auto values = vector<3>(*scale);
        for (std::size_t col = 0; col < 3; ++col) {
            for (std::size_t row = 0; row < 3; ++row) result[col * 4 + row] *= values[col];
        }
    }
    if (translation) {
        const auto values = vector<3>(*translation);
        std::ranges::copy(values, result.begin() + 12);
    }
    return result;
}

Vec3 transformPoint(const Matrix& matrix, const Vec3& position) {
    Vec3 result{};
    for (std::size_t i = 0; i < 3; ++i) {
        result[i] = matrix[i] * position[0] + matrix[i + 4] * position[1] + matrix[i + 8] * position[2] + matrix[i + 12];
    }
    require(finite(result));
    return result;
}

Vec3 crossProduct(const Vec3& a, const Vec3& b) {
    return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}

struct NormalMatrix {
    std::array<Vec3, 3> basis{};
    double determinant = 0;

    Vec3 apply(const Vec3& normal) const {
        require(determinant != 0, Error::unsupported);
        Vec3 result{};
        for (std::size_t i = 0; i < 3; ++i) {
            result[i] = basis[0][i] * normal[0] + basis[1][i] * normal[1] + basis[2][i] * normal[2];
        }
        const auto length = std::hypot(result[0], result[1], result[2]);
        require(length > 0 && std::isfinite(length));
        for (auto& value : result) value /= determinant < 0 ? -length : length;
        return result;
    }
};

NormalMatrix normalMatrix(const Matrix& matrix) {
    const auto column = [&](std::size_t i) {
        const auto offset = i * 4;
        return Vec3{matrix[offset], matrix[offset + 1], matrix[offset + 2]};
    };
    const auto a = column(0);
    const auto b = column(1);
    const auto c = column(2);
    NormalMatrix result{{crossProduct(b, c), crossProduct(c, a), crossProduct(a, b)}, 0};
    result.determinant = a[0] * result.basis[0][0] + a[1] * result.basis[0][1] + a[2] * result.basis[0][2];
    require(std::isfinite(result.determinant));
    return result;
}

constexpr auto absent = std::numeric_limits<std::size_t>::max();
using Attributes = std::array<std::size_t, 5>;

class GltfReader {
public:
    GltfReader(const Json& root, const std::vector<Accessor>& accessors, Work& work)
        : root_(root), accessors_(accessors), work_(work), meshes_(array(root, "meshes")),
          nodes_(array(root, "nodes")), children_(nodes_.size()), parentCount_(nodes_.size()), visited_(nodes_.size()) {}

    Mesh read() {
        mesh_.unit = Unit::meter;
        mesh_.upAxis = UpAxis::y;
        materials();
        groups();
        if (!array(root_, "animations").empty()) work_.notice("notice.models.geometry_lost");
        const auto& scenes = array(root_, "scenes");
        if (scenes.empty() && nodes_.empty()) {
            require(!root_.find("scene"));
            for (const auto& item : meshes_) meshInstance(item, identity, {});
        } else {
            hierarchy();
            if (!scenes.empty()) {
                const auto selection = integer(root_, "scene", 0);
                require(selection < scenes.size() && scenes[selection].isObject());
                if (scenes.size() > 1) work_.notice("notice.models.geometry_lost");
                for (const auto& entry : array(scenes[selection], "nodes")) {
                    const auto index = natural(entry);
                    require(index < nodes_.size() && parentCount_[index] == 0);
                    visit(index, identity, 1);
                }
            } else {
                require(!root_.find("scene"));
                for (std::size_t i = 0; i < nodes_.size(); ++i) {
                    work_.check();
                    if (parentCount_[i] == 0) visit(i, identity, 1);
                }
            }
        }
        return std::move(mesh_);
    }

private:
    void materials() {
        for (const auto& item : array(root_, "materials", maxNames)) {
            work_.check();
            require(item.isObject());
            Material material{std::string(string(item, "name"))};
            validateName(material.name);
            if (const auto* pbr = item.find("pbrMetallicRoughness")) {
                require(pbr->isObject());
                if (const auto* color = pbr->find("baseColorFactor")) material.baseColor = vector<4>(*color);
                for (const auto& property : pbr->asObject()) {
                    const auto& [key, value] = property;
                    if (key != "baseColorFactor" &&
                        !((key == "metallicFactor" || key == "roughnessFactor") && value.isNumber() && value.asDouble() == 1)) {
                        work_.notice("notice.models.materials_lost");
                    }
                }
            }
            const auto mode = string(item, "alphaMode");
            if ((mode != "BLEND" && (material.baseColor[3] != 1 || (mode != "OPAQUE" && !mode.empty()))) ||
                item["doubleSided"].asBool()) work_.notice("notice.models.materials_lost");
            for (const auto& property : item.asObject()) {
                const auto& key = property.first;
                if (key != "name" && key != "pbrMetallicRoughness" && key != "alphaMode" && key != "doubleSided" && key != "extras") {
                    work_.notice("notice.models.materials_lost");
                }
            }
            append(mesh_.materials, std::move(material), maxNames);
        }
    }

    void groups() {
        const auto& extras = root_["extras"];
        if (extras.isObject() && extras.find("mt_groups")) {
            customGroups_ = true;
            for (const auto& item : array(extras, "mt_groups", maxNames)) {
                work_.check();
                require(item.isString());
                validateName(item.asString());
                append(mesh_.groups, item.asString(), maxNames);
            }
        }
    }

    void hierarchy() {
        for (std::size_t i = 0; i < nodes_.size(); ++i) {
            work_.check();
            require(nodes_[i].isObject());
            for (const auto& child : array(nodes_[i], "children")) {
                const auto index = natural(child);
                require(index < nodes_.size() && ++parentCount_[index] == 1);
                children_[i].push_back(index);
            }
        }
        std::vector<std::pair<std::size_t, std::size_t>> pending;
        for (std::size_t i = 0; i < nodes_.size(); ++i) {
            if (parentCount_[i] == 0) pending.emplace_back(i, 1);
        }
        std::size_t count = 0;
        while (!pending.empty()) {
            work_.check();
            const auto [index, depth] = pending.back();
            pending.pop_back();
            ++count;
            require(depth <= maxNodeDepth, Error::limit);
            for (auto child : children_[index]) pending.emplace_back(child, depth + 1);
        }
        require(count == nodes_.size());
    }

    void visit(std::size_t index, const Matrix& parent, std::size_t depth) {
        work_.check();
        require(!visited_[index] && depth <= maxNodeDepth);
        visited_[index] = true;
        const auto& node = nodes_[index];
        const auto world = multiply(parent, localMatrix(node));
        if (const auto* mesh = node.find("mesh")) {
            const auto id = natural(*mesh);
            require(id < meshes_.size());
            require(!node.find("skin"), Error::unsupported);
            if (node.find("weights")) work_.notice("notice.models.geometry_lost");
            meshInstance(meshes_[id], world, string(node, "name"));
        }
        for (const auto child : children_[index]) visit(child, world, depth + 1);
    }

    const Accessor& accessor(std::size_t index) const {
        require(index < accessors_.size());
        return accessors_[index];
    }

    Attributes attributes(const Json& primitive) {
        const auto& fields = primitive["attributes"];
        require(fields.isObject());
        const Attributes result{natural(fields["POSITION"]), integer(fields, "NORMAL", absent),
            integer(fields, "TEXCOORD_0", absent), integer(fields, "COLOR_0", absent), integer(fields, "_MT_PRESENCE", absent)};
        if (fields.asObject().size() > static_cast<std::size_t>(std::ranges::count_if(result,
                [](auto index) { return index != absent; }))) work_.notice("notice.models.attributes_lost");
        return result;
    }

    const Accessor* attribute(std::size_t index, std::size_t count, std::size_t components, bool colorOrUv) const {
        if (index == absent) return nullptr;
        const auto& item = accessor(index);
        require(!item.matrix && item.count == count &&
            (item.components == components || (components == 4 && item.components == 3)));
        const bool quantized = colorOrUv && item.normalized && (item.type == 5121 || item.type == 5123);
        require(item.type == 5126 || quantized, Error::unsupported);
        return &item;
    }

    std::uint32_t vertices(const Attributes& fields, const Matrix& world, const NormalMatrix& rotation) {
        const auto& positions = accessor(fields[0]);
        require(positions.type == 5126 && positions.components == 3, Error::unsupported);
        const auto count = positions.count;
        require(count <= maxItems - mesh_.vertices.size(), Error::limit);
        const auto* normals = attribute(fields[1], count, 3, false);
        const auto* texcoords = attribute(fields[2], count, 2, true);
        const auto* colors = attribute(fields[3], count, 4, true);
        const auto* masks = fields[4] == absent ? nullptr : &accessor(fields[4]);
        if (masks) require(masks->type == 5121 && masks->components == 1 && masks->count == count && !masks->normalized);
        const auto first = static_cast<std::uint32_t>(mesh_.vertices.size());
        for (std::size_t i = 0; i < count; ++i) {
            work_.check();
            const auto mask = masks ? static_cast<unsigned>(masks->at<1>(i)[0]) : 7u;
            require(mask <= 7);
            Vertex vertex{};
            vertex.position = transformPoint(world, positions.at<3>(i));
            if (normals && (mask & 1) != 0) vertex.normal = rotation.apply(normals->at<3>(i));
            if (texcoords && (mask & 2) != 0) vertex.texcoord = texcoords->at<2>(i);
            if (colors && (mask & 4) != 0) {
                if (colors->components == 3) {
                    const auto rgb = colors->at<3>(i);
                    vertex.color = Color{rgb[0], rgb[1], rgb[2], 1};
                } else vertex.color = colors->at<4>(i);
            }
            mesh_.vertices.push_back(vertex);
        }
        return first;
    }

    std::optional<std::uint32_t> group(const Json& primitive, std::optional<std::uint32_t> fallback) const {
        if (!customGroups_) return fallback;
        const auto* id = primitive["extras"].find("mt_group");
        if (!id) return {};
        const auto index = natural(*id);
        require(index < mesh_.groups.size());
        return static_cast<std::uint32_t>(index);
    }

    void triangles(const Json& primitive, std::size_t mode, std::uint32_t first, std::size_t vertexCount,
                   bool mirrored, std::optional<std::uint32_t> groupId) {
        const auto id = integer(primitive, "indices", absent);
        const auto* indices = id == absent ? nullptr : &accessor(id);
        if (indices) require(indices->components == 1 && !indices->normalized &&
            (indices->type == 5121 || indices->type == 5123 || indices->type == 5125));
        const auto count = indices ? indices->count : vertexCount;
        require(count >= 3 && (mode != 4 || count % 3 == 0));
        const auto faceCount = mode == 4 ? count / 3 : count - 2;
        require(faceCount <= maxItems - mesh_.triangles.size(), Error::limit);
        Triangle triangle{};
        triangle.group = group(primitive, groupId);
        if (const auto* material = primitive.find("material")) {
            const auto index = natural(*material);
            require(index < mesh_.materials.size());
            triangle.material = static_cast<std::uint32_t>(index);
        }
        const auto indexAt = [&](std::size_t i) {
            const auto index = indices ? static_cast<std::size_t>(indices->at<1>(i)[0]) : i;
            require(index < vertexCount && (!indices ||
                ((indices->type != 5121 || index != 255) && (indices->type != 5123 || index != 65535))));
            return first + static_cast<std::uint32_t>(index);
        };
        for (std::size_t i = 0; i < faceCount; ++i) {
            work_.check();
            if (mode == 4) triangle.vertices = {indexAt(i * 3), indexAt(i * 3 + 1), indexAt(i * 3 + 2)};
            else if (mode == 5) triangle.vertices = {indexAt(i + i % 2), indexAt(i + 1 - i % 2), indexAt(i + 2)};
            else triangle.vertices = {indexAt(0), indexAt(i + 1), indexAt(i + 2)};
            if (mirrored) std::swap(triangle.vertices[1], triangle.vertices[2]);
            mesh_.triangles.push_back(triangle);
        }
    }

    void meshInstance(const Json& item, const Matrix& world, std::string_view nodeName) {
        work_.check();
        require(item.isObject());
        const auto& primitives = array(item, "primitives", maxPrimitives);
        require(primitives.size() <= maxPrimitives - primitivesSeen_, Error::limit);
        primitivesSeen_ += primitives.size();
        require(!primitives.empty());
        const auto rotation = normalMatrix(world);
        const auto name = nodeName.empty() ? string(item, "name") : nodeName;
        std::optional<std::uint32_t> groupId;
        if (!name.empty() && !customGroups_) {
            validateName(name);
            groupId = append(mesh_.groups, std::string(name), maxNames);
        }
        if (item.find("weights")) work_.notice("notice.models.geometry_lost");
        std::map<Attributes, std::uint32_t> cache;
        for (const auto& primitive : primitives) {
            work_.check();
            require(primitive.isObject());
            const auto mode = integer(primitive, "mode", 4);
            require(mode <= 6);
            if (mode < 4) {
                work_.notice("notice.models.geometry_lost");
                continue;
            }
            require(!primitive["extensions"].find("KHR_draco_mesh_compression"), Error::unsupported);
            if (primitive.find("targets")) work_.notice("notice.models.geometry_lost");
            const auto fields = attributes(primitive);
            auto found = cache.find(fields);
            if (found == cache.end()) found = cache.emplace(fields, vertices(fields, world, rotation)).first;
            triangles(primitive, mode, found->second, accessor(fields[0]).count, rotation.determinant < 0, groupId);
        }
    }

    const Json& root_;
    const std::vector<Accessor>& accessors_;
    Work& work_;
    const Json::Array& meshes_;
    const Json::Array& nodes_;
    std::vector<std::vector<std::size_t>> children_;
    std::vector<unsigned int> parentCount_;
    std::vector<bool> visited_;
    std::size_t primitivesSeen_ = 0;
    bool customGroups_ = false;
    Mesh mesh_;
};

void appendU32(std::string& out, std::uint32_t value) {
    for (unsigned int i = 0; i < 32; i += 8) out += static_cast<char>(value >> i);
}

Vec3 orient(Vec3 value, UpAxis up) {
    if (up == UpAxis::x) return {-value[1], value[0], value[2]};
    if (up == UpAxis::z) return {value[0], value[2], -value[1]};
    return value;
}

template<std::size_t Size>
void appendFloats(std::string& data, const std::array<double, Size>& values, Work& work) {
    for (const auto value : values) {
        const auto encoded = float32(value);
        if (value != 0 && encoded == 0) work.notice("notice.models.precision_lost");
        appendU32(data, std::bit_cast<std::uint32_t>(encoded));
    }
}

template<std::size_t Size>
Json jsonVector(const std::array<double, Size>& values) {
    Json::Array result;
    for (auto value : values) result.emplace_back(value);
    return result;
}

std::string encodeBase64(std::string_view data, Work& work) {
    std::string result = "data:application/octet-stream;base64,";
    result.reserve(result.size() + (data.size() + 2) / 3 * 4);
    for (std::size_t i = 0; i < data.size(); i += 3) {
        if ((i & 4095) == 0) work.check();
        const auto count = (std::min)(std::size_t{3}, data.size() - i);
        std::uint32_t value = 0;
        for (std::size_t j = 0; j < count; ++j) {
            value |= static_cast<std::uint32_t>(static_cast<unsigned char>(data[i + j])) << (16 - 8 * j);
        }
        for (std::size_t j = 0; j < 4; ++j) result += j <= count ? alphabet[(value >> (18 - 6 * j)) & 63] : '=';
    }
    return result;
}

class GltfWriter {
public:
    GltfWriter(const Mesh& mesh, Work& work) : mesh_(mesh), work_(work) {}

    void write(Format format, std::ostream& out) {
        const auto estimated = mesh_.vertices.size() * stride + mesh_.triangles.size() * 12;
        require(estimated <= maxBytes, Error::limit);
        if (format == Format::gltf) require((estimated + 2) / 3 * 4 < maxJson, Error::limit);
        data_.reserve(estimated);
        writeVertices();
        const auto vertexLength = data_.size();
        writeTriangles();
        Json buffer = Json::Object{{"byteLength", data_.size()}};
        if (format == Format::gltf) buffer["uri"] = encodeBase64(data_, work_);
        auto root = rootObject(std::move(buffer), vertexLength);
        work_.check();
        auto json = dumpJson(root);
        require(json.size() <= maxJson, Error::limit);
        work_.check();
        if (format == Format::glb) writeGlb(out, json);
        else output(out, json);
    }

private:
    static constexpr std::size_t stride = 52;

    void writeVertices() {
        if (mesh_.unit == Unit::unknown || mesh_.upAxis == UpAxis::unknown) work_.notice("notice.models.metadata_assumed");
        const auto scale = meters(mesh_.unit);
        for (const auto& vertex : mesh_.vertices) {
            work_.check();
            auto position = orient(vertex.position, mesh_.upAxis);
            for (std::size_t i = 0; i < position.size(); ++i) {
                const auto value = position[i] * scale;
                position[i] = static_cast<double>(float32(value));
                if (value != 0 && position[i] == 0) work_.notice("notice.models.precision_lost");
                minimum_[i] = (std::min)(position[i], minimum_[i]);
                maximum_[i] = (std::max)(position[i], maximum_[i]);
            }
            appendFloats(data_, position, work_);
            auto normal = vertex.normal ? orient(*vertex.normal, mesh_.upAxis) : Vec3{0, 1, 0};
            const auto length = std::hypot(normal[0], normal[1], normal[2]);
            if (vertex.normal && (length == 0 || !std::isfinite(length) || std::abs(length - 1) > 1e-6)) {
                work_.notice("notice.models.normals_changed");
            }
            const bool hasNormal = vertex.normal && length > 0 && std::isfinite(length);
            if (hasNormal) {
                for (auto& value : normal) value /= length;
            } else normal = {0, 1, 0};
            appendFloats(data_, normal, work_);
            appendFloats(data_, vertex.texcoord.value_or(Vec2{}), work_);
            appendFloats(data_, vertex.color.value_or(Color{1, 1, 1, 1}), work_);
            const auto mask = (hasNormal ? 1u : 0u) | (vertex.texcoord ? 2u : 0u) | (vertex.color ? 4u : 0u);
            appendU32(data_, mask);
            presence_ |= mask;
            common_ &= mask;
        }
    }

    Json accessorJson(std::size_t view, std::size_t offset, std::size_t type, std::size_t count, std::string_view shape) const {
        return Json::Object{{"bufferView", view}, {"byteOffset", offset},
            {"componentType", type}, {"count", count}, {"type", shape}};
    }

    Json attributeSet() {
        auto position = accessorJson(0, 0, 5126, mesh_.vertices.size(), "VEC3");
        position["min"] = jsonVector(minimum_);
        position["max"] = jsonVector(maximum_);
        accessors_.push_back(std::move(position));
        Json::Object attributes{{"POSITION", 0}};
        const auto add = [&](std::string_view name, std::size_t offset, std::size_t type, std::string_view shape) {
            attributes.emplace_back(std::string(name), Json(accessors_.size()));
            accessors_.push_back(accessorJson(0, offset, type, mesh_.vertices.size(), shape));
        };
        if ((presence_ & 1) != 0) add("NORMAL", 12, 5126, "VEC3");
        if ((presence_ & 2) != 0) add("TEXCOORD_0", 24, 5126, "VEC2");
        if ((presence_ & 4) != 0) add("COLOR_0", 32, 5126, "VEC4");
        if (presence_ != common_) add("_MT_PRESENCE", 48, 5121, "SCALAR");
        return attributes;
    }

    void writeTriangles() {
        const auto attributes = attributeSet();
        const auto firstByte = data_.size();
        for (std::size_t begin = 0; begin < mesh_.triangles.size();) {
            work_.check();
            const auto& first = mesh_.triangles[begin];
            const auto offset = data_.size() - firstByte;
            auto end = begin;
            do {
                work_.check();
                for (const auto index : mesh_.triangles[end].vertices) appendU32(data_, index);
                ++end;
            } while (end < mesh_.triangles.size() && mesh_.triangles[end].group == first.group &&
                mesh_.triangles[end].material == first.material);
            require(primitives_.size() < maxPrimitives, Error::limit);
            Json value = Json::Object{{"attributes", attributes}, {"indices", accessors_.size()}};
            if (first.material) value["material"] = *first.material;
            if (first.group) value["extras"] = Json::Object{{"mt_group", *first.group}};
            accessors_.push_back(accessorJson(1, offset, 5125, 3 * (end - begin), "SCALAR"));
            primitives_.push_back(std::move(value));
            begin = end;
        }
    }

    Json::Array materials() {
        Json::Array result;
        for (const auto& material : mesh_.materials) {
            work_.check();
            Json value = Json::Object{{"name", material.name},
                {"pbrMetallicRoughness", Json::Object{{"baseColorFactor", jsonVector(material.baseColor)}}}};
            if (material.baseColor[3] < 1) value["alphaMode"] = "BLEND";
            result.push_back(std::move(value));
        }
        return result;
    }

    Json rootObject(Json buffer, std::size_t vertexLength) {
        Json::Array groups;
        for (const auto& name : mesh_.groups) {
            work_.check();
            groups.emplace_back(name);
        }
        Json::Object root{
            {"asset", Json::Object{{"version", "2.0"}}}, {"scene", 0},
            {"scenes", Json::Array{Json::Object{{"nodes", Json::Array{0}}}}},
            {"nodes", Json::Array{Json::Object{{"mesh", 0}}}},
            {"meshes", Json::Array{Json::Object{{"primitives", std::move(primitives_)}}}},
            {"extras", Json::Object{{"mt_groups", std::move(groups)}}},
            {"buffers", Json::Array{std::move(buffer)}},
            {"bufferViews", Json::Array{
                Json::Object{{"buffer", 0}, {"byteLength", vertexLength}, {"byteStride", stride}, {"target", 34962}},
                Json::Object{{"buffer", 0}, {"byteOffset", vertexLength}, {"byteLength", data_.size() - vertexLength}, {"target", 34963}}}},
            {"accessors", std::move(accessors_)}
        };
        if (!mesh_.materials.empty()) root.emplace_back("materials", materials());
        return root;
    }

    void output(std::ostream& out, std::string_view data) const {
        for (std::size_t offset = 0; offset < data.size(); offset += 65536) {
            work_.check();
            emit(out, data.substr(offset, 65536));
        }
    }

    void writeGlb(std::ostream& out, std::string& json) const {
        json.append((4 - json.size() % 4) % 4, ' ');
        const auto length = 28 + json.size() + data_.size();
        require(length <= maxBytes && json.size() <= maxJson, Error::limit);
        putBinary(out, glbMagic);
        putBinary(out, std::uint32_t{2});
        putBinary(out, static_cast<std::uint32_t>(length));
        putBinary(out, static_cast<std::uint32_t>(json.size()));
        putBinary(out, jsonChunk);
        output(out, json);
        putBinary(out, static_cast<std::uint32_t>(data_.size()));
        putBinary(out, binChunk);
        output(out, data_);
    }

    const Mesh& mesh_;
    Work& work_;
    std::string data_;
    Json::Array accessors_;
    Json::Array primitives_;
    unsigned int presence_ = 0;
    unsigned int common_ = 7;
    Vec3 minimum_{std::numeric_limits<double>::max(), std::numeric_limits<double>::max(), std::numeric_limits<double>::max()};
    Vec3 maximum_{-std::numeric_limits<double>::max(), -std::numeric_limits<double>::max(), -std::numeric_limits<double>::max()};
};

}

Mesh readGltf(Format format, std::string_view input, const ReadOptions& options, Work& work) {
    const auto chunks = split(format, input, work);
    const auto root = document(chunks.json, work);
    const auto& asset = root["asset"];
    require(asset.isObject());
    require(string(asset, "version") == "2.0", Error::unsupported);
    const auto minimum = string(asset, "minVersion");
    require(minimum.empty() || minimum == "2.0", Error::unsupported);
    require(array(root, "extensionsRequired").empty(), Error::unsupported);
    const auto buffers = readBuffers(root, chunks, options, work);
    const auto views = readViews(root, buffers, work);
    const auto accessors = readAccessors(root, views, work);
    return GltfReader(root, accessors, work).read();
}

void writeGltf(Format format, const Mesh& mesh, std::ostream& out, Work& work) {
    GltfWriter(mesh, work).write(format, out);
}

}
