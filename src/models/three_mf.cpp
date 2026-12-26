#include "three_mf.h"

namespace mt::models::detail {
namespace {

bool sameText(std::string_view left, std::string_view right) {
    const auto lower = [](char ch) { return ch >= 'A' && ch <= 'Z' ? static_cast<char>(ch + ('a' - 'A')) : ch; };
    return left.size() == right.size() &&
        std::ranges::equal(left, right, [&](char a, char b) { return lower(a) == lower(b); });
}

int hexDigit(char ch) {
    if (ch >= '0' && ch <= '9') return ch - '0';
    if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
    if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
    return -1;
}

}

Transform parseTransform(std::string_view text) {
    Transform result{};
    for (auto& value : result) value = number<double>(take(text));
    require(trim(text).empty());
    return result;
}

Transform combine(const Transform& inner, const Transform& outer) {
    Transform result{};
    for (std::size_t row = 0; row < 4; ++row) {
        for (std::size_t column = 0; column < 3; ++column) {
            double value = row == 3 ? outer[9 + column] : 0;
            for (std::size_t k = 0; k < 3; ++k) value += inner[row * 3 + k] * outer[k * 3 + column];
            result[row * 3 + column] = value;
        }
    }
    return result;
}

Vec3 apply(const Transform& m, const Vec3& p) {
    return {p[0] * m[0] + p[1] * m[3] + p[2] * m[6] + m[9],
        p[0] * m[1] + p[1] * m[4] + p[2] * m[7] + m[10],
        p[0] * m[2] + p[1] * m[5] + p[2] * m[8] + m[11]};
}

double determinant(const Transform& m) {
    return m[0] * (m[4] * m[8] - m[5] * m[7]) - m[1] * (m[3] * m[8] - m[5] * m[6]) +
        m[2] * (m[3] * m[7] - m[4] * m[6]);
}

std::optional<Unit> unitFromName(std::string_view name, double& scale) {
    scale = 1;
    if (name == "micron") {
        scale = 0.001;
        return Unit::millimeter;
    }
    if (name == "millimeter") return Unit::millimeter;
    if (name == "centimeter") return Unit::centimeter;
    if (name == "meter") return Unit::meter;
    if (name == "inch") return Unit::inch;
    if (name == "foot") return Unit::foot;
    return std::nullopt;
}

std::string_view unitName(Unit unit) {
    switch (unit) {
    case Unit::meter: return "meter";
    case Unit::centimeter: return "centimeter";
    case Unit::inch: return "inch";
    case Unit::foot: return "foot";
    case Unit::unknown: case Unit::millimeter: break;
    }
    return "millimeter";
}

std::string partName(std::string_view target) {
    std::string result;
    for (std::size_t i = 0; i < target.size(); ++i) {
        if (target[i] == '%') {
            require(i + 2 < target.size(), Error::reference);
            const auto high = hexDigit(target[i + 1]);
            const auto low = hexDigit(target[i + 2]);
            require(high >= 0 && low >= 0, Error::reference);
            result.push_back(static_cast<char>(high * 16 + low));
            i += 2;
        } else {
            result.push_back(target[i]);
        }
    }
    while (result.starts_with('/')) result.erase(0, 1);
    require(!result.empty() && result.size() <= maxName && result.find('\\') == result.npos &&
        result.find('\0') == result.npos, Error::reference);
    std::string_view rest = result;
    while (!rest.empty()) {
        const auto end = rest.find('/');
        const auto segment = rest.substr(0, end);
        require(!segment.empty() && segment != "." && segment != "..", Error::reference);
        rest = end == rest.npos ? std::string_view{} : rest.substr(end + 1);
    }
    return result;
}

const formats::ZipEntry* findEntry(const formats::ZipReader& archive, std::string_view name) {
    if (const auto* entry = archive.find(name)) return entry;
    for (const auto& entry : archive.entries()) {
        if (!entry.directory && sameText(entry.name, name)) return &entry;
    }
    return nullptr;
}

}
