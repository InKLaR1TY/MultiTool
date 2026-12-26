#include "slides_detail.h"

#include <algorithm>
#include <charconv>
#include <cmath>

namespace mt::documents {

void Presentation::notice(std::string key, std::string detail) {
    Notice added{std::move(key), std::move(detail)};
    if (std::ranges::find(notices, added) == notices.end()) notices.push_back(std::move(added));
}

namespace slides {

std::string_view attribute(const XmlNode* node, std::string_view name) {
    return node ? node->attribute(name).value_or(std::string_view{}) : std::string_view{};
}

const XmlNode* sub(const XmlNode* node, std::string_view name) {
    return node ? node->child(name) : nullptr;
}

bool element(const XmlNode& node, std::string_view name) {
    return node.kind == XmlNode::Kind::Element && node.localName() == name;
}

std::optional<double> number(std::string_view text) {
    while (!text.empty() && (text.front() == ' ' || text.front() == '+')) text.remove_prefix(1);
    double result = 0;
    const auto end = text.data() + text.size();
    if (text.empty() || std::from_chars(text.data(), end, result).ec != std::errc{} || !std::isfinite(result)) return {};
    return std::clamp(result, -1e9, 1e9);
}

std::optional<double> lengthPt(std::string_view text) {
    while (!text.empty() && text.front() == ' ') text.remove_prefix(1);
    while (!text.empty() && text.back() == ' ') text.remove_suffix(1);
    double amount = 0;
    const auto end = text.data() + text.size();
    const auto parsed = std::from_chars(text.data(), end, amount);
    if (text.empty() || parsed.ec != std::errc{} || !std::isfinite(amount)) return {};
    const std::string_view unit(parsed.ptr, static_cast<std::size_t>(end - parsed.ptr));
    double factor = 1;
    if (unit == "cm") factor = 72 / 2.54;
    else if (unit == "mm") factor = 72 / 25.4;
    else if (unit == "in" || unit == "inch") factor = 72;
    else if (unit == "pc") factor = 12;
    else if (unit == "px") factor = 0.75;
    else if (!unit.empty() && unit != "pt") return {};
    return std::clamp(amount * factor, -1e6, 1e6);
}

std::optional<std::uint32_t> hexColor(std::string_view text) {
    if (text.starts_with('#')) text.remove_prefix(1);
    std::uint32_t result = 0;
    if (text.size() != 6 || std::from_chars(text.data(), text.data() + 6, result, 16).ptr != text.data() + 6) return {};
    return result;
}

std::uint32_t luminance(std::uint32_t color, double mod, double off) {
    const double red = (color >> 16 & 255) / 255.0, green = (color >> 8 & 255) / 255.0, blue = (color & 255) / 255.0;
    const double high = std::max({red, green, blue}), low = std::min({red, green, blue}), range = high - low;
    double hue = 0, saturation = 0, light = (high + low) / 2;
    if (range > 1e-9) {
        saturation = light > 0.5 ? range / (2 - high - low) : range / (high + low);
        if (high == red) hue = (green - blue) / range + (green < blue ? 6 : 0);
        else if (high == green) hue = (blue - red) / range + 2;
        else hue = (red - green) / range + 4;
        hue /= 6;
    }
    light = std::clamp(light * mod + off, 0.0, 1.0);
    const auto channel = [](double bottom, double top, double at) {
        if (at < 0) at += 1;
        if (at > 1) at -= 1;
        if (at < 1.0 / 6) return bottom + (top - bottom) * 6 * at;
        if (at < 0.5) return top;
        if (at < 2.0 / 3) return bottom + (top - bottom) * (2.0 / 3 - at) * 6;
        return bottom;
    };
    double outRed = light, outGreen = light, outBlue = light;
    if (saturation > 0) {
        const double upper = light < 0.5 ? light * (1 + saturation) : light + saturation - light * saturation;
        const double lower = 2 * light - upper;
        outRed = channel(lower, upper, hue + 1.0 / 3);
        outGreen = channel(lower, upper, hue);
        outBlue = channel(lower, upper, hue - 1.0 / 3);
    }
    const auto byte = [](double amount) { return static_cast<std::uint32_t>(std::lround(std::clamp(amount, 0.0, 1.0) * 255)); };
    return byte(outRed) << 16 | byte(outGreen) << 8 | byte(outBlue);
}

std::uint32_t mix(std::uint32_t color, std::uint32_t target, double amount) {
    amount = std::clamp(amount, 0.0, 1.0);
    std::uint32_t result = 0;
    for (int shift = 0; shift <= 16; shift += 8) {
        const double from = color >> shift & 255, to = target >> shift & 255;
        result |= static_cast<std::uint32_t>(std::lround(from + (to - from) * amount)) << shift;
    }
    return result;
}

std::string resolvePath(std::string_view folder, std::string_view target) {
    const std::string joined = target.starts_with('/') ? std::string(target.substr(1)) : std::string(folder) + std::string(target);
    std::vector<std::string> parts;
    std::size_t start = 0;
    while (start <= joined.size()) {
        auto end = joined.find('/', start);
        if (end == std::string::npos) end = joined.size();
        const auto piece = joined.substr(start, end - start);
        if (piece == "..") {
            if (!parts.empty()) parts.pop_back();
        } else if (!piece.empty() && piece != ".") parts.push_back(piece);
        start = end + 1;
    }
    std::string result;
    for (const auto& piece : parts) result += (result.empty() ? "" : "/") + piece;
    return result;
}

std::string folderOf(std::string_view path) {
    const auto slash = path.rfind('/');
    return slash == std::string_view::npos ? std::string{} : std::string(path.substr(0, slash + 1));
}

std::string toLower(std::string_view text) {
    std::string result(text);
    std::ranges::transform(result, result.begin(), [](char letter) { return letter >= 'A' && letter <= 'Z' ? static_cast<char>(letter + 32) : letter; });
    return result;
}

bool safeLink(std::string_view address) {
    const auto lower = toLower(address.substr(0, 12));
    return lower.starts_with("http://") || lower.starts_with("https://") || lower.starts_with("mailto:") || address.starts_with('#');
}

std::string utf8(char32_t code) {
    std::string text;
    if (code < 0x80) text += static_cast<char>(code);
    else if (code < 0x800) text += {static_cast<char>(0xC0 | code >> 6), static_cast<char>(0x80 | (code & 63))};
    else if (code < 0x10000) text += {static_cast<char>(0xE0 | code >> 12), static_cast<char>(0x80 | (code >> 6 & 63)), static_cast<char>(0x80 | (code & 63))};
    else text += {static_cast<char>(0xF0 | code >> 18), static_cast<char>(0x80 | (code >> 12 & 63)), static_cast<char>(0x80 | (code >> 6 & 63)),
        static_cast<char>(0x80 | (code & 63))};
    return text;
}

namespace {

std::string letters(int value, bool upper) {
    std::string text;
    while (value > 0 && text.size() < 8) {
        --value;
        text.insert(text.begin(), static_cast<char>((upper ? 'A' : 'a') + value % 26));
        value /= 26;
    }
    return text;
}

std::string roman(int value, bool upper) {
    static constexpr std::pair<int, std::string_view> parts[]{{1000, "m"}, {900, "cm"}, {500, "d"}, {400, "cd"}, {100, "c"}, {90, "xc"},
        {50, "l"}, {40, "xl"}, {10, "x"}, {9, "ix"}, {5, "v"}, {4, "iv"}, {1, "i"}};
    if (value <= 0 || value >= 5000) return std::to_string(value);
    std::string text;
    for (const auto& [amount, sign] : parts) {
        for (; value >= amount; value -= amount) text += sign;
    }
    if (upper) std::ranges::transform(text, text.begin(), [](char letter) { return static_cast<char>(letter - 32); });
    return text;
}

}

std::string numberText(int value, std::string_view scheme) {
    std::string body;
    if (scheme.starts_with("alphaLc") || scheme == "a") body = letters(value, false);
    else if (scheme.starts_with("alphaUc") || scheme == "A") body = letters(value, true);
    else if (scheme.starts_with("romanLc") || scheme == "i") body = roman(value, false);
    else if (scheme.starts_with("romanUc") || scheme == "I") body = roman(value, true);
    else body = std::to_string(value);
    if (scheme.size() <= 1) return body;
    if (scheme.ends_with("ParenBoth")) return "(" + body + ")";
    if (scheme.ends_with("ParenR")) return body + ")";
    if (scheme.ends_with("Plain")) return body;
    return body + ".";
}

bool hasText(const std::vector<SlideParagraph>& paragraphs) {
    return std::ranges::any_of(paragraphs, [](const SlideParagraph& paragraph) {
        return std::ranges::any_of(paragraph.runs, [](const SlideRun& run) { return !run.text.empty(); });
    });
}

std::string plain(const std::vector<SlideParagraph>& paragraphs) {
    std::string text;
    for (const auto& paragraph : paragraphs) {
        std::string line;
        for (const auto& run : paragraph.runs) line += run.lineBreak ? " " : run.text;
        if (line.empty()) continue;
        if (!text.empty()) text += ' ';
        text += line;
    }
    return text;
}

void Package::checkStop() const {
    if (options_.read.stop.stop_requested()) throw Failure{{std::string(formats::cancelledKey), {}}};
}

XmlNode Package::xml(std::string_view path) {
    checkStop();
    auto bytes = archive_.read(path, options_.read.maxXmlBytes, options_.read.stop);
    if (!bytes) throw Failure{bytes.error()};
    formats::XmlTreeOptions tree;
    tree.maxBytes = options_.read.maxXmlBytes;
    tree.reader.stop = options_.read.stop;
    auto parsed = formats::parseXml(formats::ByteView(*bytes), tree);
    if (!parsed) throw Failure{parsed.error()};
    return std::move(*parsed);
}

std::optional<std::size_t> Package::picture(const std::string& path) {
    if (const auto known = pictures_.find(path); known != pictures_.end()) return known->second;
    const auto* entry = archive_.find(path);
    if (!entry) {
        presentation_.notice("notice.documents.broken_picture", path);
        return {};
    }
    if (entry->size > options_.read.maxPictureBytes || pictureBytes_ + entry->size > options_.read.maxPicturesBytes) {
        presentation_.notice("notice.documents.large_picture", path);
        return {};
    }
    auto bytes = archive_.read(*entry, options_.read.maxPictureBytes, options_.read.stop);
    if (!bytes) {
        if (bytes.cancelled()) throw Failure{bytes.error()};
        presentation_.notice("notice.documents.broken_picture", path);
        return {};
    }
    pictureBytes_ += bytes->size();
    const auto type = pictureType(*bytes);
    if (type.empty()) {
        presentation_.notice("notice.documents.broken_picture", path);
        return {};
    }
    auto& list = presentation_.pictures;
    std::size_t index = list.size();
    for (std::size_t at = 0; at < list.size(); ++at) {
        if (list[at].bytes == *bytes) index = at;
    }
    if (index == list.size()) list.push_back({path.substr(path.rfind('/') + 1), type, std::move(*bytes)});
    pictures_.emplace(path, index);
    return index;
}

bool Package::countShape() {
    if (++shapes_ <= options_.maxShapes) return true;
    presentation_.notice("notice.documents.slides_limit");
    return false;
}

bool Package::countRun() {
    if (++runs_ <= options_.maxRuns) return true;
    presentation_.notice("notice.documents.slides_limit");
    return false;
}

void Package::checkDepth(std::size_t depth) const {
    if (depth > options_.maxDepth) throw Failure{{"error.documents.too_complex", {}}};
}

Result<Presentation> openAndRead(const std::filesystem::path& path, const SlideOptions& options, const std::function<void(Package&)>& work) {
    auto file = formats::InputFile::open(path);
    if (!file) return file.error();
    std::array<std::uint8_t, 4> head{};
    if ((*file)->size() >= head.size() && (*file)->readAt(0, head)) {
        constexpr std::array<std::uint8_t, 4> compound{0xD0, 0xCF, 0x11, 0xE0};
        if (head == compound) return Error{"error.documents.old_or_locked_slides", {}};
    }
    auto archive = formats::ZipReader::open(std::shared_ptr<formats::RandomAccess>(std::move(*file)));
    if (!archive) return Error{"error.documents.not_slides", archive.error().key};
    Presentation presentation;
    try {
        Package package(std::move(*archive), options, presentation);
        work(package);
    } catch (const Failure& failure) {
        return failure.error;
    }
    return presentation;
}

}

Result<Presentation> readPptx(const std::filesystem::path& path, const SlideOptions& options) {
    return slides::openAndRead(path, options, [](slides::Package& package) { slides::pptxPresentation(package); });
}

Result<Presentation> readOdp(const std::filesystem::path& path, const SlideOptions& options) {
    return slides::openAndRead(path, options, [](slides::Package& package) { slides::odpPresentation(package); });
}

Result<Presentation> readSlides(const std::filesystem::path& path, const SlideOptions& options) {
    return slides::openAndRead(path, options, [](slides::Package& package) {
        if (package.has("ppt/presentation.xml") || package.has("[Content_Types].xml")) slides::pptxPresentation(package);
        else if (package.has("content.xml")) slides::odpPresentation(package);
        else throw slides::Failure{{"error.documents.not_slides", {}}};
    });
}

}
