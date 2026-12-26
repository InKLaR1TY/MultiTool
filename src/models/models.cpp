#include "detail.h"
#include "formats/io.h"
#include "shared/strings.h"

#include <Windows.h>
#include <memory>
#include <numbers>

namespace mt::models::detail {

std::string load(std::istream& stream, Work& work) {
    std::string result;
    std::array<char, 65536> block{};
    auto* buffer = stream.rdbuf();
    require(buffer && !stream.bad() && !stream.fail(), Error::io);
    for (;;) {
        work.check();
        const auto count = buffer->sgetn(block.data(), static_cast<std::streamsize>(block.size()));
        require(count >= 0, Error::io);
        const auto size = static_cast<std::size_t>(count);
        require(size <= maxBytes - result.size(), Error::limit);
        if (size == 0) return result;
        result.append(block.data(), size);
        work.report(result.size());
    }
}

bool validUtf8(std::string_view text) {
    return utf8ToWide(text).has_value();
}

std::string_view trim(std::string_view text) {
    const auto start = text.find_first_not_of(" \t\r\n");
    if (start == text.npos) return {};
    return text.substr(start, text.find_last_not_of(" \t\r\n") - start + 1);
}

std::string_view take(std::string_view& text) {
    const auto start = text.find_first_not_of(" \t\r\n");
    if (start == text.npos) {
        text = {};
        return {};
    }
    text.remove_prefix(start);
    const auto end = text.find_first_of(" \t\r\n");
    const auto result = text.substr(0, end);
    text.remove_prefix(end == text.npos ? text.size() : end + 1);
    return result;
}

std::string_view line(std::string_view& text) {
    const auto end = text.find('\n');
    const auto value = text.substr(0, end);
    require(value.size() <= maxLine, Error::limit);
    text.remove_prefix(end == text.npos ? text.size() : end + 1);
    return trim(value);
}

std::string_view textInput(std::string_view text) {
    if (text.starts_with("\xef\xbb\xbf")) text.remove_prefix(3);
    require(text.find('\0') == text.npos);
    return text;
}

void validateName(std::string_view name) {
    require(name.size() <= maxName, Error::limit);
    require(validUtf8(name) && std::ranges::none_of(name, [](char ch) {
        return static_cast<unsigned char>(ch) < 32 || ch == 127;
    }));
}

namespace {

constexpr std::array<std::string_view, 6> unitNames{"unknown", "m", "cm", "mm", "in", "ft"};
constexpr std::array<std::string_view, 4> axisNames{"unknown", "x", "y", "z"};

bool safeSegment(std::string_view segment) {
    if (segment.empty() || segment.ends_with('.') || segment.ends_with(' ')) return false;
    if (segment.find_first_of("\\:*?\"<>|") != segment.npos) return false;
    if (std::ranges::any_of(segment, [](char ch) { return static_cast<unsigned char>(ch) < 32; })) return false;
    const auto stem = trim(segment.substr(0, segment.find('.')));
    std::string upper(stem);
    for (auto& ch : upper) {
        if (ch >= 'a' && ch <= 'z') ch = static_cast<char>(ch - 'a' + 'A');
    }
    if (upper == "CON" || upper == "PRN" || upper == "AUX" || upper == "NUL" ||
        upper == "CONIN$" || upper == "CONOUT$") return false;
    if (upper.starts_with("COM") || upper.starts_with("LPT")) {
        const auto suffix = std::string_view(upper).substr(3);
        if ((suffix.size() == 1 && suffix[0] >= '0' && suffix[0] <= '9') ||
            suffix == "\xc2\xb9" || suffix == "\xc2\xb2" || suffix == "\xc2\xb3") return false;
    }
    return true;
}

std::string decodeUri(std::string_view uri) {
    require(uri.size() <= 3 * maxName && uri.find_first_of("?#") == uri.npos, Error::reference);
    std::string decoded;
    for (std::size_t i = 0; i < uri.size(); ++i) {
        const auto ch = uri[i];
        if (ch != '%') {
            decoded += ch;
            continue;
        }
        require(uri.size() - i >= 3, Error::reference);
        unsigned int value = 0;
        const char* start = uri.data() + i + 1;
        const auto parsed = std::from_chars(start, start + 2, value, 16);
        require(parsed.ec == std::errc{} && parsed.ptr == start + 2 && value != '/', Error::reference);
        decoded += static_cast<char>(value);
        i += 2;
    }
    return decoded;
}

struct CloseHandleGuard {
    void operator()(void* handle) const { if (handle != INVALID_HANDLE_VALUE) CloseHandle(handle); }
};

using Handle = std::unique_ptr<void, CloseHandleGuard>;

bool localPath(std::wstring_view path) {
    if (path.starts_with(L"\\\\?\\")) path.remove_prefix(4);
    if (path.size() < 3 || path[1] != L':' || (path[2] != L'\\' && path[2] != L'/')) return false;
    if (!((path[0] >= L'A' && path[0] <= L'Z') || (path[0] >= L'a' && path[0] <= L'z'))) return false;
    const wchar_t drive[]{path[0], L':', L'\\', L'\0'};
    const auto type = GetDriveTypeW(drive);
    return type == DRIVE_FIXED || type == DRIVE_REMOVABLE || type == DRIVE_RAMDISK || type == DRIVE_CDROM;
}

std::wstring finalPath(HANDLE handle) {
    const auto size = GetFinalPathNameByHandleW(handle, nullptr, 0, FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
    require(size > 0 && size <= 32768, Error::reference);
    std::wstring path(size, L'\0');
    const auto length = GetFinalPathNameByHandleW(handle, path.data(), size, FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
    require(length > 0 && length < size, Error::reference);
    path.resize(length);
    require(localPath(path), Error::reference);
    return path;
}

bool missing(DWORD error) {
    return error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND;
}

}

bool safeReference(std::string_view reference) {
    if (reference.empty() || reference.size() > maxName || !validUtf8(reference)) return false;
    std::size_t segments = 0;
    for (;;) {
        const auto end = reference.find('/');
        if (++segments > 64 || !safeSegment(reference.substr(0, end))) return false;
        if (end == reference.npos) return true;
        reference.remove_prefix(end + 1);
    }
}

std::optional<std::string> loadSide(const std::filesystem::path& root, std::string_view reference,
                                    bool uri, Work& work, bool optional) {
    work.check();
    const auto decoded = uri ? decodeUri(reference) : std::string(reference);
    require(safeReference(decoded), Error::reference);
    if (root.empty()) {
        if (optional) return std::nullopt;
        throw Error::reference;
    }
    const auto absolute = std::filesystem::absolute(root).lexically_normal().wstring();
    require(localPath(absolute), Error::reference);
    Handle folder(CreateFileW(absolute.c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE,
                              nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr));
    require(folder.get() != INVALID_HANDLE_VALUE, Error::reference);
    auto path = finalPath(folder.get());
    if (!path.ends_with(L'\\')) path += L'\\';
    const auto prefix = path;
    std::vector<Handle> parents;
    std::string_view remaining(decoded);
    Handle file;
    for (;;) {
        work.check();
        const auto slash = remaining.find('/');
        const bool last = slash == remaining.npos;
        path += *utf8ToWide(remaining.substr(0, slash));
        Handle child(CreateFileW(path.c_str(), last ? GENERIC_READ : FILE_READ_ATTRIBUTES, FILE_SHARE_READ,
                                 nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS,
                                 nullptr));
        if (child.get() == INVALID_HANDLE_VALUE) {
            const auto error = GetLastError();
            if (optional && missing(error)) return std::nullopt;
            throw missing(error) ? Error::reference : Error::io;
        }
        BY_HANDLE_FILE_INFORMATION info{};
        require(GetFileInformationByHandle(child.get(), &info) != 0, Error::io);
        require((info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) == 0, Error::reference);
        require(((info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0) == last, Error::reference);
        if (last) {
            file = std::move(child);
            break;
        }
        parents.push_back(std::move(child));
        path += L'\\';
        remaining.remove_prefix(slash + 1);
    }
    require(finalPath(file.get()).starts_with(prefix), Error::reference);
    LARGE_INTEGER size{};
    require(GetFileSizeEx(file.get(), &size) && size.QuadPart >= 0, Error::io);
    require(static_cast<unsigned long long>(size.QuadPart) <= maxBytes - work.sideBytes, Error::limit);
    std::string data(static_cast<std::size_t>(size.QuadPart), '\0');
    std::size_t offset = 0;
    while (offset < data.size()) {
        work.check();
        const auto amount = static_cast<DWORD>((std::min)(std::size_t{65536}, data.size() - offset));
        DWORD actual = 0;
        require(ReadFile(file.get(), data.data() + offset, amount, &actual, nullptr) && actual > 0, Error::io);
        offset += actual;
    }
    work.sideBytes += data.size();
    return data;
}

void parseMetadata(std::string_view text, Mesh& mesh) {
    const auto key = take(text);
    const auto value = take(text);
    if (key == "mt_unit") {
        const auto index = std::ranges::find(unitNames, value);
        if (index != unitNames.end()) mesh.unit = static_cast<Unit>(index - unitNames.begin());
    } else if (key == "mt_up") {
        const auto index = std::ranges::find(axisNames, value);
        if (index != axisNames.end()) mesh.upAxis = static_cast<UpAxis>(index - axisNames.begin());
    }
}

void putMetadata(std::ostream& out, const Mesh& mesh, std::string_view prefix) {
    if (mesh.unit != Unit::unknown) {
        emit(out, prefix);
        emit(out, "mt_unit ");
        emit(out, unitNames[static_cast<std::size_t>(mesh.unit)]);
        emit(out, "\n");
    }
    if (mesh.upAxis != UpAxis::unknown) {
        emit(out, prefix);
        emit(out, "mt_up ");
        emit(out, axisNames[static_cast<std::size_t>(mesh.upAxis)]);
        emit(out, "\n");
    }
}

double meters(Unit unit) {
    constexpr std::array<double, 6> scales{1, 1, 0.01, 0.001, 0.0254, 0.3048};
    return scales[static_cast<std::size_t>(unit)];
}

void lostGroups(const Mesh& mesh, Work& work) {
    if (!mesh.groups.empty()) work.notice("notice.models.groups_lost");
}

void lostMaterials(const Mesh& mesh, Work& work) {
    if (!mesh.materials.empty()) work.notice("notice.models.materials_lost");
}

Vec3 faceNormal(const Vec3& a, const Vec3& b, const Vec3& c) {
    const Vec3 u{b[0] - a[0], b[1] - a[1], b[2] - a[2]};
    const Vec3 v{c[0] - a[0], c[1] - a[1], c[2] - a[2]};
    Vec3 normal{u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0]};
    const auto length = std::hypot(normal[0], normal[1], normal[2]);
    if (!std::isfinite(length) || length == 0) return {};
    for (auto& value : normal) value /= length;
    return normal;
}

namespace {

double cross(const Vec2& a, const Vec2& b, const Vec2& c) {
    return (b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0]);
}

std::vector<Vec2> project(const Mesh& mesh, std::span<const std::uint32_t> polygon) {
    double scale = 0;
    for (const auto index : polygon) {
        for (const auto value : mesh.vertices[index].position) scale = (std::max)(scale, std::abs(value));
    }
    require(scale > 0);
    Vec3 normal{};
    const auto normalized = [&](std::size_t i) {
        const auto& p = mesh.vertices[polygon[i]].position;
        return Vec3{p[0] / scale, p[1] / scale, p[2] / scale};
    };
    auto previous = normalized(polygon.size() - 1);
    for (std::size_t i = 0; i < polygon.size(); ++i) {
        const auto current = normalized(i);
        for (std::size_t j = 0; j < 3; ++j) {
            const auto u = (j + 1) % 3;
            const auto v = (j + 2) % 3;
            normal[j] += (previous[u] - current[u]) * (previous[v] + current[v]);
        }
        previous = current;
    }
    const auto dominant = std::ranges::max_element(normal, {}, [](double value) { return std::abs(value); });
    require(*dominant != 0);
    const auto axis = static_cast<std::size_t>(dominant - normal.begin());
    std::vector<Vec2> result;
    for (std::size_t i = 0; i < polygon.size(); ++i) {
        const auto point = normalized(i);
        result.push_back({point[(axis + 1) % 3], point[(axis + 2) % 3]});
    }
    return result;
}

bool segmentsIntersect(const Vec2& a, const Vec2& b, const Vec2& c, const Vec2& d) {
    if ((std::max)(a[0], b[0]) < (std::min)(c[0], d[0]) ||
        (std::max)(c[0], d[0]) < (std::min)(a[0], b[0]) ||
        (std::max)(a[1], b[1]) < (std::min)(c[1], d[1]) ||
        (std::max)(c[1], d[1]) < (std::min)(a[1], b[1])) return false;
    return cross(a, b, c) * cross(a, b, d) <= 0 && cross(c, d, a) * cross(c, d, b) <= 0;
}

bool strictlyConvex(const std::vector<Vec2>& points, double sign) {
    double turn = 0;
    for (std::size_t i = 0; i < points.size(); ++i) {
        const auto& a = points[i];
        const auto& b = points[(i + 1) % points.size()];
        const auto& c = points[(i + 2) % points.size()];
        const auto bend = sign * cross(a, b, c);
        if (bend <= 0) return false;
        const auto dot = (b[0] - a[0]) * (c[0] - b[0]) + (b[1] - a[1]) * (c[1] - b[1]);
        turn += std::atan2(bend, dot);
    }
    return std::abs(turn - 2 * std::numbers::pi) < 1e-9;
}

void polygonStep(Work& work) {
    require(++work.polygonWork <= 25'000'000, Error::limit);
    if ((work.polygonWork & 1023) == 0) work.check();
}

}

void triangulate(Mesh& mesh, std::span<const std::uint32_t> polygon, const Triangle& metadata, Work& work) {
    require(polygon.size() >= 3);
    require(polygon.size() <= maxPolygon && polygon.size() - 2 <= maxItems - mesh.triangles.size(), Error::limit);
    for (const auto index : polygon) require(index < mesh.vertices.size());
    const auto add = [&](std::size_t a, std::size_t b, std::size_t c) {
        auto triangle = metadata;
        triangle.vertices = {polygon[a], polygon[b], polygon[c]};
        append(mesh.triangles, triangle);
    };
    const auto fan = [&] { for (std::size_t i = 1; i + 1 < polygon.size(); ++i) add(0, i, i + 1); };
    if (polygon.size() == 3) return fan();
    const auto points = project(mesh, polygon);
    double area = 0;
    for (std::size_t i = 0; i < points.size(); ++i) {
        const auto next = (i + 1) % points.size();
        if (points[i] == points[next]) return fan();
        area += cross(points.front(), points[i], points[next]);
    }
    if (area == 0) return fan();
    const auto sign = area > 0 ? 1.0 : -1.0;
    if (strictlyConvex(points, sign)) {
        for (std::size_t i = 1; i + 1 < points.size(); ++i) add(0, i, i + 1);
        return;
    }
    for (std::size_t i = 0; i < points.size(); ++i) {
        const auto next = (i + 1) % points.size();
        for (std::size_t j = i + 2; j < points.size() && (j + 1) % points.size() != i; ++j) {
            polygonStep(work);
            if (segmentsIntersect(points[i], points[next], points[j], points[(j + 1) % points.size()])) return fan();
        }
    }
    std::vector<std::size_t> remaining(points.size());
    for (std::size_t i = 0; i < points.size(); ++i) remaining[i] = i;
    while (remaining.size() > 3) {
        bool clipped = false;
        for (std::size_t i = 0; i < remaining.size(); ++i) {
            polygonStep(work);
            const auto a = remaining[(i + remaining.size() - 1) % remaining.size()];
            const auto b = remaining[i];
            const auto c = remaining[(i + 1) % remaining.size()];
            if (sign * cross(points[a], points[b], points[c]) <= 0) continue;
            if (remaining.size() == 4) {
                const auto d = remaining[(i + 2) % remaining.size()];
                if (sign * cross(points[a], points[c], points[d]) <= 0) continue;
            }
            const auto contains = [&](std::size_t p) {
                polygonStep(work);
                return p != a && p != b && p != c &&
                    sign * cross(points[a], points[b], points[p]) >= 0 &&
                    sign * cross(points[b], points[c], points[p]) >= 0 &&
                    sign * cross(points[c], points[a], points[p]) >= 0;
            };
            if (std::ranges::any_of(remaining, contains)) continue;
            add(a, b, c);
            remaining.erase(remaining.begin() + static_cast<std::ptrdiff_t>(i));
            clipped = true;
            break;
        }
        require(clipped);
    }
    require(sign * cross(points[remaining[0]], points[remaining[1]], points[remaining[2]]) > 0);
    add(remaining[0], remaining[1], remaining[2]);
}

std::string_view bytes(std::string_view& input, std::size_t count) {
    require(count <= input.size());
    const auto result = input.substr(0, count);
    input.remove_prefix(count);
    return result;
}

float float32(double value) {
    require(std::isfinite(value) && std::abs(value) <= std::numeric_limits<float>::max(), Error::unsupported);
    return static_cast<float>(value);
}

void emit(std::ostream& out, std::string_view data) {
    if (!data.empty()) out.write(data.data(), static_cast<std::streamsize>(data.size()));
    require(out.good(), Error::io);
}

void putNumber(std::ostream& out, double value) {
    std::array<char, 64> text{};
    const auto converted = std::to_chars(text.data(), text.data() + text.size(), value);
    require(converted.ec == std::errc{});
    emit(out, {text.data(), static_cast<std::size_t>(converted.ptr - text.data())});
}

void putIndex(std::ostream& out, std::uint32_t value) {
    std::array<char, 16> text{};
    const auto converted = std::to_chars(text.data(), text.data() + text.size(), value);
    emit(out, {text.data(), static_cast<std::size_t>(converted.ptr - text.data())});
}

}

namespace mt::models {
namespace detail {
std::string_view errorKey(Error error) {
    switch (error) {
    case Error::invalid: return "error.models.invalid";
    case Error::unsupported: return "error.models.unsupported";
    case Error::limit: return "error.models.limit";
    case Error::io: return "error.models.io";
    case Error::cancelled: return "error.models.cancelled";
    case Error::reference: return "error.models.reference";
    case Error::empty: return "error.models.empty";
    }
    return "error.models.invalid";
}
}

namespace {
using namespace detail;

void validate(const Mesh& mesh, Work& work) {
    require(!mesh.triangles.empty(), Error::empty);
    require(mesh.vertices.size() <= maxVertices && mesh.triangles.size() <= maxItems &&
        mesh.groups.size() <= maxNames && mesh.materials.size() <= maxNames, Error::limit);
    require(mesh.unit >= Unit::unknown && mesh.unit <= Unit::foot &&
        mesh.upAxis >= UpAxis::unknown && mesh.upAxis <= UpAxis::z);
    for (const auto& vertex : mesh.vertices) {
        work.check();
        require(finite(vertex.position) && (!vertex.normal || finite(*vertex.normal)) &&
            (!vertex.texcoord || finite(*vertex.texcoord)) && (!vertex.color || colorRange(*vertex.color)));
    }
    for (const auto& triangle : mesh.triangles) {
        work.check();
        for (const auto index : triangle.vertices) require(index < mesh.vertices.size());
        require(!triangle.group || *triangle.group < mesh.groups.size());
        require(!triangle.material || *triangle.material < mesh.materials.size());
    }
    for (const auto& group : mesh.groups) validateName(group);
    for (const auto& material : mesh.materials) {
        validateName(material.name);
        require(colorRange(material.baseColor));
    }
}

Mesh parse(Format format, std::string_view data, const ReadOptions& options, Work& work) {
    switch (format) {
    case Format::stl: case Format::stlText: case Format::stlBinary: break;
    case Format::obj: return readObj(data, options, work);
    case Format::ply: case Format::plyText: case Format::plyLittleEndian: case Format::plyBigEndian:
        return readPly(format, data, work);
    case Format::gltf: case Format::glb: return readGltf(format, data, options, work);
    case Format::threeMf: return readThreeMf(data, work);
    }
    throw Error::unsupported;
}

void serialize(Format format, const Mesh& mesh, std::ostream& out, const WriteOptions& options, Work& work) {
    switch (format) {
    case Format::stl: case Format::stlText: case Format::stlBinary: writeStl(format, mesh, out, work); return;
    case Format::obj: writeObj(mesh, out, options, work); return;
    case Format::ply: case Format::plyText: case Format::plyLittleEndian: case Format::plyBigEndian:
        writePly(format, mesh, out, work); return;
    case Format::gltf: case Format::glb: writeGltf(format, mesh, out, work); return;
    case Format::threeMf: writeThreeMf(mesh, out, work); return;
    }
    throw Error::unsupported;
}

bool stl(Format format) {
    return format == Format::stl || format == Format::stlText || format == Format::stlBinary;
}

class ModelSink final : public std::streambuf {
public:
    ModelSink(formats::OutputFile& file, Work& work) : file_(file), work_(work) {}

protected:
    std::streamsize xsputn(const char* data, std::streamsize length) override {
        const auto size = static_cast<std::size_t>(length);
        if (size > maxBytes - done_) {
            limited = true;
            return 0;
        }
        if (!file_.write(formats::asBytes({data, size}))) return 0;
        done_ += size;
        return length;
    }

public:
    bool limited = false;

private:
    formats::OutputFile& file_;
    Work& work_;
    std::size_t done_ = 0;
};
}

ReadResult readMesh(Format format, std::istream& input, const ReadOptions& options) noexcept {
    ReadResult result;
    result.status = run(options.stop, options.progress, [&](Work& work) {
        if (stl(format)) result.mesh = readStl(format, input, work);
        else result.mesh = parse(format, load(input, work), options, work);
        validate(result.mesh, work);
        work.check();
    });
    if (!result.status) result.mesh = {};
    return result;
}

Status writeMesh(Format format, const Mesh& mesh, std::ostream& output, const WriteOptions& options) noexcept {
    return run(options.stop, options.progress, [&](Work& work) {
        validate(mesh, work);
        require(output.good(), Error::io);
        serialize(format, mesh, output, options, work);
        work.check();
    });
}

FileResult writeMeshFile(Format format, const Mesh& mesh, const std::filesystem::path& output,
                         const WriteOptions& options) noexcept {
    FileResult result;
    result.status = run(options.stop, options.progress, [&](Work& work) {
        require(!options.objMaterials, Error::unsupported);
        validate(mesh, work);
        auto file = formats::OutputFile::create(output);
        require(static_cast<bool>(file), Error::io);
        ModelSink buffer(**file, work);
        std::ostream stream(&buffer);
        try {
            serialize(format, mesh, stream, options, work);
        } catch (Error error) {
            throw buffer.limited ? Error::limit : error;
        }
        work.check();
        auto path = (*file)->commit();
        require(static_cast<bool>(path), Error::io);
        result.path = *std::move(path);
    });
    return result;
}

}
