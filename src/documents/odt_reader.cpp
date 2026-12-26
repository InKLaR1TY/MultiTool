#include "odt_rtf_common.h"

#include "formats/xml.h"
#include "formats/zip.h"

#include <array>
#include <map>

namespace mt::documents {
namespace {

using namespace office_formats;
using formats::XmlNode;

constexpr std::string_view readKey = "error.documents.read_odt";
constexpr std::string_view mathNamespace = "http://www.w3.org/1998/Math/MathML";

std::optional<double> length(std::string_view value) {
    constexpr std::pair<std::string_view, double> units[]{{"pt", 1.0}, {"cm", 72 / 2.54}, {"mm", 72 / 25.4}, {"in", 72.0}, {"pc", 12.0}, {"px", 0.75}};
    for (const auto& [unit, scale] : units) {
        if (const auto number = decimal(value, unit)) return bounded(*number * scale);
    }
    return {};
}

std::optional<std::uint32_t> color(std::string_view value) {
    if (value.size() != 7 || value[0] != '#') return {};
    std::uint32_t result{};
    const auto [end, error] = std::from_chars(value.data() + 1, value.data() + 7, result, 16);
    if (error != std::errc{} || end != value.data() + 7) return {};
    return result;
}

std::optional<Edge> border(std::string_view value) {
    if (value.empty()) return {};
    Edge edge;
    if (value == "none" || value == "hidden") return edge;
    while (!value.empty()) {
        const auto end = value.find(' ');
        const auto word = value.substr(0, end);
        if (const auto width = length(word)) edge.widthPt = std::clamp(*width, 0.0, 12.0);
        else if (const auto shade = color(word)) edge.color = *shade;
        else if (word == "thin") edge.widthPt = 0.5;
        else if (word == "medium") edge.widthPt = 1.5;
        else if (word == "thick") edge.widthPt = 3;
        if (end == value.npos) break;
        value.remove_prefix(end + 1);
    }
    return edge;
}

void borders(std::array<Edge, 4>& edges, const XmlNode& props) {
    if (const auto all = props.attribute("border")) {
        if (const auto edge = border(*all)) edges.fill(*edge);
    }
    constexpr std::pair<std::string_view, std::size_t> sides[]{{"border-top", 0}, {"border-right", 1}, {"border-bottom", 2}, {"border-left", 3}};
    for (const auto& [name, side] : sides) {
        if (const auto value = props.attribute(name)) {
            if (const auto edge = border(*value)) edges[side] = *edge;
        }
    }
}

std::string unquoted(std::string_view value) {
    value = value.substr(0, value.find(','));
    while (!value.empty() && (value.front() == '\'' || value.front() == '"' || value.front() == ' ')) value.remove_prefix(1);
    while (!value.empty() && (value.back() == '\'' || value.back() == '"' || value.back() == ' ')) value.remove_suffix(1);
    return std::string(value.substr(0, 128));
}

std::optional<formats::Bytes> base64(std::string_view text, std::uint64_t maxBytes) {
    formats::Bytes bytes;
    std::uint32_t buffer = 0;
    int bits = 0;
    for (const char letter : text) {
        int value = 0;
        if (letter >= 'A' && letter <= 'Z') value = letter - 'A';
        else if (letter >= 'a' && letter <= 'z') value = letter - 'a' + 26;
        else if (letter >= '0' && letter <= '9') value = letter - '0' + 52;
        else if (letter == '+') value = 62;
        else if (letter == '/') value = 63;
        else if (letter == '=') break;
        else if (formats::detail::isSpace(letter)) continue;
        else return {};
        buffer = buffer << 6 | static_cast<std::uint32_t>(value);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            bytes.push_back(static_cast<std::uint8_t>(buffer >> bits));
            if (bytes.size() > maxBytes) return {};
        }
    }
    return bytes;
}

struct Style {
    std::string parent, display;
    const XmlNode* text = nullptr;
    const XmlNode* paragraph = nullptr;
    const XmlNode* cell = nullptr;
    const XmlNode* column = nullptr;
    const XmlNode* row = nullptr;
    const XmlNode* list = nullptr;
    int outline = 0;
};

struct ListLevel {
    bool ordered = false;
    int start = 1;
    std::string format = "1", prefix, suffix, bullet;
};

struct ListState {
    std::uint32_t id = 0;
    std::string style;
    std::array<std::optional<int>, 10> numbers;
};

enum class Scope { Content, Styles };

class OdtReader {
public:
    OdtReader(const ReadOptions& options, const formats::ZipReader* archive) : options_(options), archive_(archive) {}

    Document read(const XmlNode& content, const XmlNode* styles, const XmlNode* meta) {
        if (styles) collectStyles(*styles, Scope::Styles);
        collectStyles(content, Scope::Content);
        if (styles) masterPages(*styles);
        if (meta) readMeta(*meta);
        const auto* body = content.child("body");
        const auto* text = body ? body->child("text") : nullptr;
        if (!text) fail(std::string(readKey), "office:text");
        scope_ = Scope::Content;
        blocks(*text, document_.blocks, 0);
        return std::move(document_);
    }

private:
    using Styles = std::map<std::string, Style, std::less<>>;

    static std::string key(std::string_view family, std::string_view name) {
        return std::string(family) + '\n' + std::string(name);
    }

    void collectStyles(const XmlNode& root, Scope scope) {
        auto& own = scope == Scope::Content ? content_ : stylesAuto_;
        if (const auto* faces = root.child("font-face-decls")) {
            for (const auto& face : faces->children) {
                if (face.localName() != "font-face") continue;
                if (const auto name = face.attribute("name")) faces_[std::string(*name)] = unquoted(face.attribute("font-family").value_or(*name));
            }
        }
        if (const auto* common = root.child("styles")) addStyles(*common, common_);
        if (const auto* automatic = root.child("automatic-styles")) addStyles(*automatic, own);
    }

    void addStyles(const XmlNode& group, Styles& target) {
        for (const auto& node : group.children) {
            stop(options_.stop);
            const auto name = node.localName();
            if (name == "default-style" && node.attribute("family") == "paragraph") {
                if (const auto* props = node.child("text-properties")) {
                    applyText(document_.text, *props);
                    if (document_.language.empty()) {
                        const auto language = props->attribute("language");
                        const auto country = props->attribute("country");
                        if (language && *language != "none") document_.language = std::string(*language) + (country && *country != "none" ? "-" + std::string(*country) : "");
                    }
                }
                continue;
            }
            if (name == "page-layout") {
                if (const auto own = node.attribute("name")) layouts_[std::string(*own)] = &node;
                continue;
            }
            const auto own = node.attribute("name");
            if (!own) continue;
            if (name == "list-style") {
                Style style;
                style.list = &node;
                target[key("list", *own)] = style;
                continue;
            }
            if (name != "style") continue;
            Style style;
            style.parent = std::string(node.attribute("parent-style-name").value_or(""));
            style.display = std::string(node.attribute("display-name").value_or(*own));
            style.text = node.child("text-properties");
            style.paragraph = node.child("paragraph-properties");
            style.cell = node.child("table-cell-properties");
            style.column = node.child("table-column-properties");
            style.row = node.child("table-row-properties");
            style.outline = integer(node.attribute("default-outline-level").value_or(""));
            target[key(node.attribute("family").value_or(""), *own)] = style;
        }
    }

    const Style* find(std::string_view family, std::string_view name, bool common) const {
        if (name.empty()) return nullptr;
        const auto wanted = key(family, name);
        if (!common) {
            const auto& own = scope_ == Scope::Content ? content_ : stylesAuto_;
            if (const auto found = own.find(wanted); found != own.end()) return &found->second;
        }
        const auto found = common_.find(wanted);
        return found == common_.end() ? nullptr : &found->second;
    }

    std::vector<const Style*> chain(std::string_view family, std::string_view name) const {
        std::vector<const Style*> result;
        for (auto* style = find(family, name, false); style && result.size() < 32; style = find(family, style->parent, true)) result.push_back(style);
        std::ranges::reverse(result);
        return result;
    }

    std::string font(std::string_view name) const {
        const auto found = faces_.find(name);
        return found == faces_.end() ? unquoted(name) : found->second;
    }

    void applyText(TextStyle& style, const XmlNode& props) const {
        for (const auto& attribute : props.attributes) {
            const auto name = attribute.localName();
            const std::string_view value = attribute.value;
            if (name == "font-weight") style.bold = value == "bold" || integer(value) >= 600;
            else if (name == "font-style") style.italic = value == "italic" || value == "oblique";
            else if (name == "text-underline-style") style.underline = value != "none";
            else if (name == "text-line-through-style") style.strike = value != "none";
            else if (name == "font-variant") style.smallCaps = value == "small-caps";
            else if (name == "color") { if (const auto shade = color(value)) style.color = shade; }
            else if (name == "background-color") style.background = color(value);
            else if (name == "font-size") { if (const auto size = length(value)) style.sizePt = std::clamp(*size, 1.0, 1000.0); }
            else if (name == "font-name") style.font = font(value);
            else if (name == "font-family") style.font = unquoted(value);
            else if (name == "text-position") {
                const auto first = value.substr(0, value.find(' '));
                if (first == "super") style.script = Script::Superscript;
                else if (first == "sub") style.script = Script::Subscript;
                else if (const auto shift = decimal(first, "%")) style.script = *shift > 0 ? Script::Superscript : *shift < 0 ? Script::Subscript : Script::None;
            }
        }
    }

    TextStyle textStyle(std::string_view family, std::string_view name, TextStyle style) const {
        for (const auto* own : chain(family, name)) {
            if (own->text) applyText(style, *own->text);
        }
        return style;
    }

    static void applyParagraph(Block& block, const XmlNode& props) {
        for (const auto& attribute : props.attributes) {
            const auto name = attribute.localName();
            const std::string_view value = attribute.value;
            const auto amount = length(value);
            if (name == "text-align") {
                block.align = value == "center" ? Align::Center : value == "end" || value == "right" ? Align::End : value == "justify" ? Align::Justify : Align::Start;
            } else if (name == "margin-left" && amount) block.leftPt = *amount;
            else if (name == "margin-right" && amount) block.rightPt = *amount;
            else if (name == "text-indent" && amount) block.firstPt = *amount;
            else if (name == "margin-top" && amount) block.beforePt = std::max(0.0, *amount);
            else if (name == "margin-bottom" && amount) block.afterPt = std::max(0.0, *amount);
            else if (name == "line-height") {
                if (const auto percent = decimal(value, "%")) { block.lineFactor = std::clamp(*percent / 100, 0.1, 10.0); block.linePt = 0; }
                else if (amount) { block.linePt = std::clamp(*amount, 0.0, 1000.0); block.lineFactor = 0; }
            } else if (name == "line-height-at-least" && amount) block.minimumLinePt = std::clamp(*amount, 0.0, 1000.0);
            else if (name == "break-before") block.pageBreakBefore = value == "page";
            else if (name == "keep-with-next") block.keepWithNext = value == "always";
            else if (name == "background-color") block.background = color(value);
        }
        borders(block.edges, props);
    }

    TextStyle paragraphStyle(Block& block, std::string_view name) {
        TextStyle style;
        for (const auto* own : chain("paragraph", name)) {
            if (own->paragraph) applyParagraph(block, *own->paragraph);
            if (own->text) applyText(style, *own->text);
            if (own->display == "Preformatted Text" || own->display == "Preformatted_20_Text") block.kind = Block::Kind::Code;
            else if (own->display == "Quotations") block.quote = 1;
        }
        return style;
    }

    int outline(std::string_view name) const {
        int level = 0;
        for (const auto* own : chain("paragraph", name)) if (own->outline > 0) level = own->outline;
        return level;
    }

    void count() { limit(++nodes_ > maxNodes); }

    void charge(std::size_t copies) {
        limit(copies > maxNodes - std::min<std::size_t>(nodes_, maxNodes));
        nodes_ += copies;
    }

    void blocks(const XmlNode& parent, std::vector<Block>& target, std::size_t depth) {
        limit(depth > maxDepth);
        for (const auto& node : parent.children) {
            stop(options_.stop);
            if (node.kind != XmlNode::Kind::Element) continue;
            count();
            const auto name = node.localName();
            if (name == "p" || name == "h") target.push_back(paragraph(node, name == "h", depth));
            else if (name == "list") list(node, target, nullptr, 0, depth);
            else if (name == "table") target.push_back(table(node, depth));
            else if (name == "frame" || (name == "a" && node.uri.find("drawing") != std::string::npos)) {
                Block block;
                Flow flow;
                if (name == "frame") frame(node, {}, {}, block.content, flow, depth);
                else inlines(node, {}, {}, block.content, flow, depth);
                if (!block.content.empty()) target.push_back(std::move(block));
            } else if (name.ends_with("-source") || name == "tracked-changes" || name.ends_with("-decls") || name == "forms") continue;
            else if (name == "section" || name == "index-body" || name == "index-title" || name.ends_with("index") ||
                name == "table-of-content" || name == "bibliography" || name == "change-region") blocks(node, target, depth + 1);
        }
    }

    struct Flow {
        bool space = true;
    };

    Block paragraph(const XmlNode& node, bool heading, std::size_t depth) {
        Block block;
        const auto styleName = node.attribute("style-name").value_or("");
        const auto style = paragraphStyle(block, styleName);
        if (heading) {
            block.kind = Block::Kind::Heading;
            auto level = integer(node.attribute("outline-level").value_or(""));
            if (level <= 0) level = outline(styleName);
            block.level = std::clamp(level <= 0 ? 1 : level, 1, 6);
        }
        Flow flow;
        flow.space = block.kind != Block::Kind::Code;
        inlines(node, style, {}, block.content, flow, depth);
        while (!block.content.empty() && block.content.back().kind == Inline::Kind::Text) {
            auto& text = block.content.back().text;
            while (!text.empty() && text.back() == ' ') text.pop_back();
            if (!text.empty()) break;
            block.content.pop_back();
        }
        return block;
    }

    static void addText(std::vector<Inline>& content, std::string_view text, const TextStyle& style, const std::string& link) {
        if (text.empty()) return;
        if (!content.empty()) {
            auto& last = content.back();
            if (last.kind == Inline::Kind::Text && last.style == style && last.link == link) {
                last.text += text;
                return;
            }
        }
        Inline part;
        part.text = std::string(text);
        part.style = style;
        part.link = link;
        content.push_back(std::move(part));
    }

    static void addMark(std::vector<Inline>& content, Inline::Kind kind, const TextStyle& style, std::string text = {}) {
        Inline part;
        part.kind = kind;
        part.style = style;
        part.text = std::move(text);
        content.push_back(std::move(part));
    }

    void inlines(const XmlNode& parent, const TextStyle& style, const std::string& link, std::vector<Inline>& content, Flow& flow, std::size_t depth) {
        limit(depth > maxDepth);
        for (const auto& node : parent.children) {
            stop(options_.stop);
            count();
            if (node.kind == XmlNode::Kind::Text) {
                std::string text;
                for (const char letter : node.text) {
                    if (formats::detail::isSpace(letter)) {
                        if (!flow.space) text += ' ';
                        flow.space = true;
                    } else {
                        text += letter;
                        flow.space = false;
                    }
                }
                addText(content, text, style, link);
                continue;
            }
            if (node.kind != XmlNode::Kind::Element) continue;
            const auto name = node.localName();
            if (name == "span") {
                inlines(node, textStyle("text", node.attribute("style-name").value_or(""), style), link, content, flow, depth + 1);
            } else if (name == "a") {
                const auto href = node.attribute("href").value_or("");
                std::string target = link;
                if (safeLink(href)) target = std::string(href);
                else if (!href.empty()) document_.notice("notice.documents.lost_links");
                inlines(node, textStyle("text", node.attribute("style-name").value_or(""), style), target, content, flow, depth + 1);
            } else if (name == "s") {
                addText(content, std::string(static_cast<std::size_t>(std::clamp(integer(node.attribute("c").value_or("1"), 1), 1, 1000)), ' '), style, link);
                flow.space = true;
            } else if (name == "tab") {
                addText(content, "\t", style, link);
                flow.space = false;
            } else if (name == "line-break") {
                addMark(content, Inline::Kind::LineBreak, style);
                flow.space = true;
            } else if (name == "bookmark" || name == "bookmark-start") {
                if (const auto mark = node.attribute("name"); mark && !mark->empty()) addMark(content, Inline::Kind::Anchor, {}, std::string(mark->substr(0, 256)));
            } else if (name == "note") {
                note(node, style, content, depth);
            } else if (name == "page-number") {
                addMark(content, Inline::Kind::PageNumber, style, "1");
                flow.space = false;
            } else if (name == "page-count") {
                addMark(content, Inline::Kind::PageCount, style, "1");
                flow.space = false;
            } else if (name == "frame") {
                frame(node, style, link, content, flow, depth);
            } else if (name == "annotation") {
                document_.notice("notice.documents.lost_comments");
            } else if (name == "custom-shape" || name == "rect" || name == "ellipse" || name == "line" || name == "polygon" ||
                name == "path" || name == "g" || name == "connector") {
                document_.notice("notice.documents.lost_shapes");
            } else if (name == "soft-page-break" || name == "bookmark-end" || name == "change-start" || name == "change-end" ||
                name == "change" || name == "note-citation" || name == "annotation-end") {
                continue;
            } else {
                inlines(node, style, link, content, flow, depth + 1);
            }
        }
    }

    void note(const XmlNode& node, const TextStyle& style, std::vector<Inline>& content, std::size_t depth) {
        const auto* body = node.child("note-body");
        if (!body) return;
        limit(document_.notes.size() >= maxNodes);
        std::vector<Block> blocksOfNote;
        blocks(*body, blocksOfNote, depth + 1);
        document_.notes.push_back(std::move(blocksOfNote));
        Inline part;
        part.kind = Inline::Kind::Note;
        part.index = document_.notes.size() - 1;
        part.style = style;
        content.push_back(std::move(part));
    }

    void frame(const XmlNode& node, const TextStyle& style, const std::string& link, std::vector<Inline>& content, Flow& flow, std::size_t depth) {
        const double width = std::clamp(length(node.attribute("width").value_or("")).value_or(0), 0.0, 4000.0);
        const double height = std::clamp(length(node.attribute("height").value_or("")).value_or(0), 0.0, 4000.0);
        std::string alternative;
        if (const auto* title = node.child("title")) alternative = title->textContent();
        else if (const auto* description = node.child("desc")) alternative = description->textContent();
        const XmlNode* image = nullptr;
        const XmlNode* object = nullptr;
        const XmlNode* box = nullptr;
        for (const auto& child : node.children) {
            const auto name = child.localName();
            if (name == "image" && !image) image = &child;
            else if (name == "object" && !object) object = &child;
            else if (name == "text-box" && !box) box = &child;
            else if (name == "object-ole") document_.notice("notice.documents.embedded_part");
        }
        if (object && formula(*object, style, content)) {
            flow.space = false;
            return;
        }
        if (image) {
            if (picture(*image, width, height, alternative, link, content)) flow.space = false;
            return;
        }
        if (object) document_.notice("notice.documents.lost_objects");
        if (box) {
            document_.notice("notice.documents.text_boxes");
            for (const auto& child : box->children) {
                if (child.localName() == "p" || child.localName() == "h") {
                    if (!flow.space) addText(content, " ", style, link);
                    flow.space = true;
                    inlines(child, style, link, content, flow, depth + 1);
                }
            }
        }
    }

    bool picture(const XmlNode& image, double width, double height, const std::string& alternative, const std::string& link, std::vector<Inline>& content) {
        std::string path(image.attribute("href").value_or(""));
        std::optional<std::size_t> index;
        if (path.empty()) {
            const auto* data = image.child("binary-data");
            if (!data) return false;
            limit(document_.pictures.size() >= maxPictures);
            auto bytes = base64(data->textContent(), options_.maxPictureBytes);
            if (!bytes) {
                document_.notice("notice.documents.large_picture");
                return false;
            }
            index = store("image", std::move(*bytes));
        } else {
            if (path.starts_with("./")) path.erase(0, 2);
            if (!archive_ || path.find("://") != path.npos || path.starts_with('/') || path.find("..") != path.npos || path.find(':') != path.npos) {
                document_.notice("notice.documents.external_picture");
                return false;
            }
            if (const auto known = pictures_.find(path); known != pictures_.end()) index = known->second;
            else {
                limit(document_.pictures.size() >= maxPictures);
                const auto* entry = archive_->find(path);
                if (!entry || !entry->readable()) {
                    document_.notice("notice.documents.broken_picture", path);
                    return false;
                }
                if (entry->size > options_.maxPictureBytes || pictureBytes_ + entry->size > options_.maxPicturesBytes) {
                    document_.notice("notice.documents.large_picture", path);
                    return false;
                }
                auto bytes = archive_->read(*entry, options_.maxPictureBytes, options_.stop);
                if (!bytes) {
                    if (bytes.cancelled()) throw Failure{bytes.error()};
                    document_.notice("notice.documents.broken_picture", path);
                    return false;
                }
                index = store(path.substr(path.rfind('/') + 1), std::move(*bytes));
                if (!index) {
                    document_.notice("notice.documents.broken_picture", path);
                    return false;
                }
                pictures_.emplace(path, *index);
            }
        }
        if (!index) return false;
        Inline part;
        part.kind = Inline::Kind::Image;
        part.index = *index;
        part.text = alternative;
        part.link = link;
        part.widthPt = width;
        part.heightPt = height;
        content.push_back(std::move(part));
        return true;
    }

    std::optional<std::size_t> store(std::string name, formats::Bytes bytes) {
        const auto type = pictureType(bytes);
        if (type.empty()) return {};
        pictureBytes_ += bytes.size();
        if (name.find('.') == name.npos) name += "." + imageExtension(type);
        return document_.addPicture({std::move(name), type, std::move(bytes)});
    }

    static XmlNode cleanMath(const XmlNode& node) {
        XmlNode result;
        result.kind = node.kind;
        result.text = node.text;
        if (node.kind != XmlNode::Kind::Element) return result;
        result.name = std::string(node.localName());
        for (const auto& attribute : node.attributes) {
            if (safeMathAttribute(attribute.name)) result.attributes.push_back({attribute.name, {}, attribute.value});
        }
        for (const auto& child : node.children) {
            if (child.kind == XmlNode::Kind::Comment) continue;
            const auto name = child.localName();
            if (child.kind == XmlNode::Kind::Element && !safeMathElement(name)) continue;
            result.children.push_back(cleanMath(child));
        }
        if (result.name == "semantics" && result.children.size() == 1) return std::move(result.children.front());
        return result;
    }

    static const XmlNode* findMath(const XmlNode& node, std::size_t depth = 0) {
        if (node.kind == XmlNode::Kind::Element && node.localName() == "math") return &node;
        if (depth > 8) return nullptr;
        for (const auto& child : node.children) {
            if (const auto* found = findMath(child, depth + 1)) return found;
        }
        return nullptr;
    }

    bool formula(const XmlNode& object, const TextStyle& style, std::vector<Inline>& content) {
        std::string path(object.attribute("href").value_or(""));
        const XmlNode* math = nullptr;
        std::optional<XmlNode> loaded;
        if (const auto* inlineMath = object.child("math")) math = inlineMath;
        else {
            if (path.starts_with("./")) path.erase(0, 2);
            if (!archive_ || path.empty() || path.find("..") != path.npos || path.find(':') != path.npos) return false;
            const auto* entry = archive_->find(path + "/content.xml");
            if (!entry || entry->size > options_.maxXmlBytes) return false;
            auto bytes = archive_->read(*entry, options_.maxXmlBytes, options_.stop);
            if (!bytes) {
                if (bytes.cancelled()) throw Failure{bytes.error()};
                return false;
            }
            formats::XmlTreeOptions tree;
            tree.maxBytes = options_.maxXmlBytes;
            tree.reader.stop = options_.stop;
            auto parsed = formats::parseXml(formats::ByteView(*bytes), tree);
            if (!parsed) {
                if (parsed.cancelled()) throw Failure{parsed.error()};
                return false;
            }
            loaded = std::move(*parsed);
            math = findMath(*loaded);
        }
        if (!math) return false;
        auto clean = cleanMath(*math);
        clean.name = "math";
        std::erase_if(clean.attributes, [](const formats::XmlAttribute& attribute) { return attribute.name == "xmlns"; });
        clean.attributes.insert(clean.attributes.begin(), {"xmlns", {}, std::string(mathNamespace)});
        formats::MemorySink sink(maxContent);
        formats::XmlWriter writer(sink, {.declaration = false});
        formats::writeXml(writer, clean);
        if (!writer.finish()) return false;
        Inline part;
        part.kind = Inline::Kind::Math;
        part.mathml = std::string(formats::asText(sink.bytes()));
        part.text = clean.textContent();
        part.style = style;
        content.push_back(std::move(part));
        return true;
    }

    ListLevel level(std::string_view styleName, int depth) const {
        ListLevel result;
        result.bullet = "\xe2\x80\xa2";
        const auto* style = find("list", styleName, false);
        if (!style || !style->list) return result;
        const XmlNode* best = nullptr;
        for (const auto& node : style->list->children) {
            if (node.kind != XmlNode::Kind::Element) continue;
            if (integer(node.attribute("level").value_or(""), 0) == depth + 1) {
                best = &node;
                break;
            }
        }
        if (!best) return result;
        if (best->localName() == "list-level-style-number") {
            result.ordered = true;
            result.format = std::string(best->attribute("num-format").value_or("1"));
            result.prefix = std::string(best->attribute("num-prefix").value_or(""));
            result.suffix = std::string(best->attribute("num-suffix").value_or(""));
            result.start = std::clamp(integer(best->attribute("start-value").value_or("1"), 1), -999999, 999999);
            if (result.format.empty()) result.ordered = false;
        } else if (best->localName() == "list-level-style-bullet") {
            if (const auto bullet = best->attribute("bullet-char"); bullet && !bullet->empty() && bullet->size() <= 8) result.bullet = std::string(*bullet);
        } else if (best->localName() == "list-level-style-image") {
            result.bullet = "\xe2\x80\xa2";
        }
        return result;
    }

    void list(const XmlNode& node, std::vector<Block>& target, ListState* parentState, int levelIndex, std::size_t depth) {
        limit(depth > maxDepth);
        ListState fresh;
        ListState* state = parentState;
        if (!state) {
            const bool continued = node.attribute("continue-numbering") == "true" || node.attribute("continue-list").has_value();
            if (continued && last_) fresh = *last_;
            else fresh.id = ++lists_;
            if (const auto styleName = node.attribute("style-name")) fresh.style = std::string(*styleName);
            else if (continued && last_) fresh.style = last_->style;
            state = &fresh;
        } else if (const auto styleName = node.attribute("style-name"); styleName && state->style.empty()) {
            state->style = std::string(*styleName);
        }
        const auto at = static_cast<std::size_t>(std::clamp(levelIndex, 0, 9));
        for (const auto& child : node.children) {
            stop(options_.stop);
            if (child.kind != XmlNode::Kind::Element) continue;
            count();
            const bool header = child.localName() == "list-header";
            if (!header && child.localName() != "list-item") continue;
            const auto own = level(state->style, static_cast<int>(at));
            std::optional<ListItem> item;
            if (!header) {
                if (const auto start = child.attribute("start-value")) state->numbers[at] = std::clamp(integer(*start, 1), -999999, 999999) - 1;
                const int number = state->numbers[at] ? *state->numbers[at] + 1 : own.start;
                state->numbers[at] = number;
                for (auto deeper = at + 1; deeper < state->numbers.size(); ++deeper) state->numbers[deeper].reset();
                item = ListItem{static_cast<int>(at), own.ordered, number,
                    own.ordered ? own.prefix + counter(number, own.format) + own.suffix : own.bullet, state->id};
            }
            bool first = true;
            for (const auto& part : child.children) {
                if (part.kind != XmlNode::Kind::Element) continue;
                const auto name = part.localName();
                if (name == "list") {
                    list(part, target, state, levelIndex + 1, depth + 1);
                    first = false;
                    continue;
                }
                std::vector<Block> produced;
                if (name == "p" || name == "h") produced.push_back(paragraph(part, name == "h", depth + 1));
                else if (name == "table") produced.push_back(table(part, depth + 1));
                else continue;
                for (auto& block : produced) {
                    if (first && item && block.kind != Block::Kind::Table) block.item = item;
                    else if (block.kind != Block::Kind::Table) block.leftPt = std::max(block.leftPt, 36.0 * (static_cast<double>(at) + 1));
                    first = false;
                    target.push_back(std::move(block));
                }
            }
            if (first && item) {
                Block empty;
                empty.item = item;
                target.push_back(std::move(empty));
            }
        }
        if (!parentState) last_ = fresh;
    }

    static Align vertical(std::string_view value) {
        return value == "middle" ? Align::Center : value == "bottom" ? Align::End : Align::Start;
    }

    void rows(const XmlNode& parent, Block& block, bool header, std::size_t depth) {
        for (const auto& node : parent.children) {
            stop(options_.stop);
            if (node.kind != XmlNode::Kind::Element) continue;
            const auto name = node.localName();
            if (name == "table-header-rows") rows(node, block, true, depth);
            else if (name == "table-rows" || name == "table-row-group") rows(node, block, header, depth);
            else if (name == "table-columns" || name == "table-header-columns" || name == "table-column-group") columns(node, block);
            else if (name == "table-column") columns(parent, block, &node);
            else if (name == "table-row") {
                Row row;
                row.header = header;
                for (const auto* style : chain("table-row", node.attribute("style-name").value_or(""))) {
                    if (!style->row) continue;
                    if (const auto height = length(style->row->attribute("row-height").value_or(style->row->attribute("min-row-height").value_or(""))))
                        row.heightPt = std::clamp(*height, 0.0, 4000.0);
                }
                const auto rowStart = nodes_;
                for (const auto& cellNode : node.children) {
                    if (cellNode.kind != XmlNode::Kind::Element || cellNode.localName() != "table-cell") continue;
                    count();
                    Cell cell;
                    cell.columns = std::clamp(integer(cellNode.attribute("number-columns-spanned").value_or("1"), 1), 1, static_cast<int>(maxColumns));
                    cell.rows = std::clamp(integer(cellNode.attribute("number-rows-spanned").value_or("1"), 1), 1, 100000);
                    for (const auto* style : chain("table-cell", cellNode.attribute("style-name").value_or(""))) {
                        if (!style->cell) continue;
                        if (const auto shade = style->cell->attribute("background-color")) cell.background = color(*shade);
                        if (const auto align = style->cell->attribute("vertical-align")) cell.vertical = vertical(*align);
                        borders(cell.edges, *style->cell);
                        if (const auto padding = length(style->cell->attribute("padding").value_or(""))) cell.paddingPt.fill(*padding);
                        constexpr std::pair<std::string_view, std::size_t> sides[]{{"padding-top", 0}, {"padding-right", 1}, {"padding-bottom", 2}, {"padding-left", 3}};
                        for (const auto& [side, at] : sides) {
                            if (const auto padding = length(style->cell->attribute(side).value_or(""))) cell.paddingPt[at] = std::clamp(*padding, 0.0, 1000.0);
                        }
                    }
                    const auto cellStart = nodes_;
                    blocks(cellNode, cell.blocks, depth + 1);
                    const auto cellSize = nodes_ - cellStart + 1;
                    const auto repeat = std::clamp(integer(cellNode.attribute("number-columns-repeated").value_or("1"), 1), 1, static_cast<int>(maxColumns));
                    limit(row.cells.size() + static_cast<std::size_t>(repeat) > maxColumns);
                    if (repeat > 1) charge(cellSize * static_cast<std::size_t>(repeat - 1));
                    for (int copy = 1; copy < repeat; ++copy) row.cells.push_back(cell);
                    row.cells.push_back(std::move(cell));
                }
                const auto repeat = std::clamp(integer(node.attribute("number-rows-repeated").value_or("1"), 1), 1, 1000);
                if (repeat > 1) charge((nodes_ - rowStart) * static_cast<std::size_t>(repeat - 1));
                for (int copy = 0; copy < repeat; ++copy) {
                    count();
                    block.rows.push_back(row);
                }
            }
        }
    }

    void columns(const XmlNode& parent, Block& block, const XmlNode* only = nullptr) {
        for (const auto& node : parent.children) {
            if (only && &node != only) continue;
            if (node.kind != XmlNode::Kind::Element || node.localName() != "table-column") continue;
            double width = 0;
            for (const auto* style : chain("table-column", node.attribute("style-name").value_or(""))) {
                if (style->column) width = length(style->column->attribute("column-width").value_or("")).value_or(width);
            }
            const auto repeat = std::clamp(integer(node.attribute("number-columns-repeated").value_or("1"), 1), 1, static_cast<int>(maxColumns));
            for (int copy = 0; copy < repeat && block.columnsPt.size() < maxColumns; ++copy) block.columnsPt.push_back(std::clamp(width, 0.0, 4000.0));
        }
    }

    Block table(const XmlNode& node, std::size_t depth) {
        limit(depth > maxDepth);
        Block block;
        block.kind = Block::Kind::Table;
        rows(node, block, false, depth + 1);
        if (std::ranges::all_of(block.columnsPt, [](double width) { return width <= 0; })) block.columnsPt.clear();
        return block;
    }

    void masterPages(const XmlNode& styles) {
        const auto* master = styles.child("master-styles");
        if (!master) return;
        const XmlNode* page = nullptr;
        for (const auto& node : master->children) {
            if (node.localName() != "master-page") continue;
            if (!page || node.attribute("name") == "Standard") page = &node;
        }
        if (!page) return;
        if (const auto layoutName = page->attribute("page-layout-name")) {
            if (const auto found = layouts_.find(*layoutName); found != layouts_.end()) {
                if (const auto* props = found->second->child("page-layout-properties")) {
                    auto& own = document_.page;
                    const auto set = [&](std::string_view name, double& target, double low) {
                        if (const auto amount = length(props->attribute(name).value_or(""))) target = std::clamp(*amount, low, 20000.0);
                    };
                    set("page-width", own.widthPt, 36);
                    set("page-height", own.heightPt, 36);
                    set("margin-top", own.topPt, 0);
                    set("margin-bottom", own.bottomPt, 0);
                    set("margin-left", own.leftPt, 0);
                    set("margin-right", own.rightPt, 0);
                    if (const auto first = props->attribute("first-page-number"); first && *first != "continue") own.firstNumber = std::clamp(integer(*first, 1), 0, 999999);
                }
            }
        }
        scope_ = Scope::Styles;
        for (const auto& node : page->children) {
            if (node.attribute("display") == "false") continue;
            const auto name = node.localName();
            if (name == "header") blocks(node, document_.header, 1);
            else if (name == "footer") blocks(node, document_.footer, 1);
            else if (name == "header-first") { blocks(node, document_.firstHeader, 1); document_.page.ownFirst = true; }
            else if (name == "footer-first") { blocks(node, document_.firstFooter, 1); document_.page.ownFirst = true; }
            else if (name == "header-left" || name == "footer-left") document_.notice("notice.documents.lost_even_pages");
        }
        scope_ = Scope::Content;
    }

    void readMeta(const XmlNode& root) {
        const auto* meta = root.localName() == "meta" ? &root : root.child("meta");
        if (!meta) return;
        for (const auto& node : meta->children) {
            const auto name = node.localName();
            if (name == "title" && document_.title.empty()) document_.title = node.textContent().substr(0, 4096);
            else if ((name == "creator" || name == "initial-creator") && document_.author.empty()) document_.author = node.textContent().substr(0, 4096);
            else if (name == "language" && document_.language.empty()) document_.language = node.textContent().substr(0, 64);
        }
    }

    const ReadOptions& options_;
    const formats::ZipReader* archive_;
    Document document_;
    Styles common_, content_, stylesAuto_;
    std::map<std::string, std::string, std::less<>> faces_;
    std::map<std::string, const XmlNode*, std::less<>> layouts_;
    std::map<std::string, std::size_t> pictures_;
    std::optional<ListState> last_;
    Scope scope_ = Scope::Content;
    std::uint32_t lists_ = 0;
    std::size_t nodes_ = 0;
    std::uint64_t pictureBytes_ = 0;
};

XmlNode parsePart(formats::ByteView bytes, const ReadOptions& options) {
    formats::XmlTreeOptions tree;
    tree.maxBytes = std::min<std::uint64_t>(options.maxXmlBytes, maxContent);
    tree.maxNodes = maxNodes * 2;
    tree.reader.stop = options.stop;
    return take(formats::parseXml(bytes, tree), readKey);
}

std::optional<XmlNode> optionalPart(const formats::ZipReader& archive, std::string_view name, const ReadOptions& options) {
    const auto* entry = archive.find(name);
    if (!entry) return {};
    limit(entry->size > options.maxXmlBytes || entry->size > maxContent);
    const auto bytes = take(archive.read(*entry, std::min<std::uint64_t>(options.maxXmlBytes, maxContent), options.stop), readKey);
    return parsePart(bytes, options);
}

}

Result<Document> readOdt(const std::filesystem::path& input, const ReadOptions& options) {
    try {
        stop(options.stop);
        auto file = take(formats::InputFile::open(input), readKey);
        limit(file->size() > maxArchive);
        std::shared_ptr<formats::RandomAccess> shared(std::move(file));
        formats::Bytes head(std::min<std::uint64_t>(shared->size(), 4));
        require(shared->readAt(0, head), readKey);
        if (head.size() == 4 && head[0] == 'P' && head[1] == 'K') {
            const auto archive = take(formats::ZipReader::open(shared), readKey);
            if (const auto* type = archive.find("mimetype")) {
                const auto bytes = take(archive.read(*type, 256, options.stop), readKey);
                const auto mime = formats::asText(bytes);
                if (!mime.starts_with("application/vnd.oasis.opendocument.text")) fail(std::string(readKey), std::string(mime.substr(0, 128)));
            }
            if (const auto* manifest = archive.find("META-INF/manifest.xml")) {
                const auto bytes = take(archive.read(*manifest, maxContent, options.stop), readKey);
                if (formats::asText(bytes).find("encryption-data") != std::string_view::npos) fail("error.documents.encrypted");
            }
            const auto content = optionalPart(archive, "content.xml", options);
            if (!content) fail(std::string(readKey), "content.xml");
            const auto styles = optionalPart(archive, "styles.xml", options);
            const auto meta = optionalPart(archive, "meta.xml", options);
            return OdtReader(options, &archive).read(*content, styles ? &*styles : nullptr, meta ? &*meta : nullptr);
        }
        limit(shared->size() > std::min<std::uint64_t>(options.maxXmlBytes, maxContent));
        formats::Bytes bytes(static_cast<std::size_t>(shared->size()));
        require(shared->readAt(0, bytes), readKey);
        const auto root = parsePart(bytes, options);
        if (root.localName() != "document") fail(std::string(readKey), "office:document");
        return OdtReader(options, nullptr).read(root, &root, root.child("meta"));
    } catch (Failure& failure) {
        return std::move(failure.error);
    } catch (const std::bad_alloc&) {
        return Error{"error.documents.odt_rtf_limit", {}};
    }
}

}
