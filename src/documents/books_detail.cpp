#include "books_detail.h"

#include "formats/detail.h"

#include <algorithm>
#include <charconv>

namespace mt::documents::books {
namespace {

using formats::detail::isSpace;

int hex(char value) {
    if (value >= '0' && value <= '9') return value - '0';
    value = formats::detail::lower(value);
    return value >= 'a' && value <= 'f' ? value - 'a' + 10 : -1;
}

std::optional<std::string> unescape(std::string_view value, bool path) {
    std::string text;
    for (std::size_t at = 0; at < value.size(); ++at) {
        char letter = value[at];
        if (letter == '%') {
            if (value.size() - at < 3) return {};
            const int high = hex(value[at + 1]), low = hex(value[at + 2]);
            if (high < 0 || low < 0) return {};
            letter = static_cast<char>(16 * high + low);
            at += 2;
            if (path && letter == '/') return {};
        }
        if (static_cast<unsigned char>(letter) < 32 || (path && (letter == ':' || letter == '\\' || letter == '?' || letter == '#'))) return {};
        text += letter;
    }
    return text;
}

void resolveNotes(std::vector<Block>& blocks, const std::map<std::string, std::size_t, std::less<>>& notes, std::stop_token stop) {
    for (auto& block : blocks) {
        checkStop(stop);
        for (auto& part : block.content) {
            if (part.link.empty() || (part.kind != Inline::Kind::Note && part.kind != Inline::Kind::Text)) continue;
            const auto found = notes.find(part.link);
            if (found != notes.end()) {
                part.kind = Inline::Kind::Note;
                part.index = found->second;
                part.link.clear();
            } else if (part.kind == Inline::Kind::Note) part.kind = Inline::Kind::Text;
        }
        for (auto& row : block.rows) for (auto& cell : row.cells) resolveNotes(cell.blocks, notes, stop);
    }
}

}

void fail(std::string_view key, std::string_view detail) {
    throw Failure{{std::string(key), std::string(detail.substr(0, 300))}};
}

void checkStop(std::stop_token stop) {
    if (stop.stop_requested()) fail(formats::cancelledKey);
}

bool blank(std::string_view text) {
    return std::ranges::all_of(text, isSpace);
}

bool word(std::string_view words, std::string_view value) {
    while (!words.empty()) {
        const auto end = words.find_first_of(" \t\r\n\f");
        if (words.substr(0, end) == value) return true;
        if (end == words.npos) break;
        words.remove_prefix(end + 1);
    }
    return false;
}

std::string trim(std::string_view text) {
    const auto first = text.find_first_not_of(" \r\n\t\f");
    return first == text.npos ? std::string{} : std::string(text.substr(first, text.find_last_not_of(" \r\n\t\f") - first + 1));
}

std::string compact(std::string_view text) {
    std::string result;
    bool space = false;
    for (const char letter : text) {
        if (isSpace(letter)) space = !result.empty();
        else {
            if (space) result += ' ';
            result += letter;
            space = false;
        }
    }
    return result;
}

int span(std::string_view text) {
    if (text.empty()) return 1;
    int value = 1;
    const auto result = std::from_chars(text.data(), text.data() + text.size(), value);
    return result.ec == std::errc{} && result.ptr == text.data() + text.size() ? std::clamp(value, 1, 1000) : 1;
}

std::string_view href(const XmlNode& node) {
    for (const auto& attribute : node.attributes) {
        if (attribute.localName() == "href" && (attribute.uri.empty() || attribute.uri == xlink)) return attribute.value;
    }
    return {};
}

std::string_view attr(const XmlNode& node, std::string_view name) {
    return node.attribute(name).value_or(std::string_view{});
}

std::string_view pictureExtension(std::string_view type) {
    if (type == "image/jpeg") return "jpg";
    if (type == "image/png") return "png";
    if (type == "image/gif") return "gif";
    if (type == "image/webp") return "webp";
    return {};
}

std::string rasterType(formats::ByteView bytes) {
    if (bytes.size() < 12) return {};
    const auto header = formats::asText(bytes.first(12));
    if (header.starts_with("\x89PNG\r\n\x1a\n")) return "image/png";
    if (header.starts_with("\xff\xd8\xff")) return "image/jpeg";
    if (header.starts_with("GIF87a") || header.starts_with("GIF89a")) return "image/gif";
    if (header.starts_with("RIFF") && header.ends_with("WEBP")) return "image/webp";
    return {};
}

std::optional<Address> resolve(std::string_view part, std::string_view address) {
    if (address.empty() || address.size() > maxAddress || address.starts_with('/')) return {};
    const auto hash = address.find('#');
    auto path = unescape(address.substr(0, hash), true);
    auto id = unescape(hash == address.npos ? std::string_view{} : address.substr(hash + 1), false);
    if (!path || !id) return {};
    if (path->empty()) return Address{std::string(part), std::move(*id)};
    std::string joined(part.substr(0, part.rfind('/') == part.npos ? 0 : part.rfind('/') + 1));
    joined += *path;
    if (joined.size() > maxAddress) return {};
    std::vector<std::string_view> segments;
    std::string_view rest(joined);
    while (!rest.empty()) {
        const auto end = rest.find('/');
        const auto segment = rest.substr(0, end);
        if (segment == "..") {
            if (segments.empty()) return {};
            segments.pop_back();
        } else if (!segment.empty() && segment != ".") segments.push_back(segment);
        if (end == rest.npos) break;
        rest.remove_prefix(end + 1);
    }
    Address result{{}, std::move(*id)};
    for (const auto segment : segments) {
        if (!result.part.empty()) result.part += '/';
        result.part += segment;
    }
    if (result.part.empty()) return {};
    return result;
}

bool webLink(std::string_view link) {
    using formats::detail::startsWithNoCase;
    return link.size() <= maxAddress && link.find_first_of("\r\n\t") == link.npos
        && (startsWithNoCase(link, "https://") || startsWithNoCase(link, "http://") || startsWithNoCase(link, "mailto:"));
}

formats::ZipReader archive(const std::filesystem::path& path, std::string_view invalid, std::stop_token stop) {
    checkStop(stop);
    auto file = need(formats::InputFile::open(path));
    if (file->size() > maxArchive) fail("error.documents.book_limit");
    auto zip = need(formats::ZipReader::open(std::shared_ptr<formats::RandomAccess>(std::move(file)), {.nameEncoding = {}, .maxEntries = maxEntries}), invalid);
    for (const auto& entry : zip.entries()) {
        checkStop(stop);
        if (entry.encrypted) fail("error.documents.book_encrypted");
    }
    return zip;
}

XmlNode xml(formats::ByteView bytes, std::uint64_t limit, std::stop_token stop, std::string_view invalid) {
    if (bytes.size() > limit) fail("error.documents.book_limit");
    formats::XmlTreeOptions options;
    options.maxBytes = limit;
    options.maxNodes = maxNodes;
    options.reader.maxDepth = maxDepth;
    options.reader.maxTokenBytes = static_cast<std::size_t>(limit);
    options.reader.stop = stop;
    return need(formats::parseXml(bytes, options), invalid);
}

Inline makeInline(Inline::Kind kind, std::string_view text) {
    Inline part;
    part.kind = kind;
    part.text = text;
    return part;
}

void addBreak(std::vector<Inline>& content) {
    content.push_back(makeInline(Inline::Kind::LineBreak));
}

void addCover(Document& document, std::size_t picture, std::string_view alt) {
    Block block;
    block.content.push_back(makeInline(Inline::Kind::Anchor, coverMarker));
    auto image = makeInline(Inline::Kind::Image, alt);
    image.index = picture;
    block.content.push_back(std::move(image));
    document.blocks.insert(document.blocks.begin(), std::move(block));
}

std::optional<std::size_t> cover(const Document& document) {
    if (document.blocks.empty()) return {};
    const auto& content = document.blocks.front().content;
    if (content.size() != 2 || content[0].kind != Inline::Kind::Anchor || content[0].text != coverMarker
        || content[1].kind != Inline::Kind::Image || content[1].index >= document.pictures.size()) return {};
    return content[1].index;
}

Targets::Target& Targets::get(const Address& address) {
    auto [at, inserted] = targets_.try_emplace(address);
    if (inserted) {
        if (targets_.size() > maxNodes) fail("error.documents.book_limit");
        at->second.id = "book-a-" + std::to_string(targets_.size());
    }
    return at->second;
}

void Targets::anchor(std::vector<Inline>& content, const Address& address) {
    auto& target = get(address);
    if (target.defined) return;
    content.push_back(makeInline(Inline::Kind::Anchor, target.id));
    target.defined = true;
}

std::string Targets::link(const Address& address) {
    auto& target = get(address);
    target.linked = true;
    return "#" + target.id;
}

void Targets::note(const Address& address, std::size_t index) {
    auto& target = get(address);
    target.defined = true;
    notes_.try_emplace("#" + target.id, index);
}

void Targets::finish(Document& document, std::stop_token stop) const {
    for (const auto& [address, target] : targets_) {
        checkStop(stop);
        if (target.linked && !target.defined) document.notice("notice.documents.book_link");
    }
    resolveNotes(document.blocks, notes_, stop);
    for (auto& note : document.notes) resolveNotes(note, notes_, stop);
}

bool Pictures::permits(std::uint64_t size) {
    checkStop(options_.stop);
    const auto total = std::min(options_.maxPicturesBytes, maxPictureTotal);
    if (document_.pictures.size() >= maxPictures || size > std::min(options_.maxPictureBytes, maxPicture) || size > total - size_) {
        document_.notice("notice.documents.large_picture");
        return false;
    }
    return true;
}

std::optional<std::size_t> Pictures::add(std::string name, formats::Bytes bytes) {
    if (!permits(bytes.size())) return {};
    auto type = rasterType(bytes);
    if (type.empty()) {
        document_.notice("notice.documents.book_picture_type");
        return {};
    }
    size_ += bytes.size();
    document_.pictures.push_back({std::move(name), std::move(type), std::move(bytes)});
    return document_.pictures.size() - 1;
}

}
