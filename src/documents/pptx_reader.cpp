#include "slides_detail.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <memory>

namespace mt::documents::slides {
namespace {

constexpr double emuPerPt = 12700;
constexpr std::string_view relationshipsUri = "http://schemas.openxmlformats.org/officeDocument/2006/relationships";

std::optional<double> emu(const XmlNode* node, std::string_view name) {
    const auto amount = number(attribute(node, name));
    return amount ? std::optional(*amount / emuPerPt) : std::nullopt;
}

std::string_view relation(const XmlNode& node, std::string_view name) {
    for (const auto& item : node.attributes) {
        if (item.localName() == name && (item.uri == relationshipsUri || item.name.starts_with("r:"))) return item.value;
    }
    return {};
}

bool flag(std::string_view text) {
    return text == "1" || text == "true" || text == "on";
}

std::string_view family(std::string_view type) {
    if (type == "title" || type == "ctrTitle") return "title";
    if (type.empty() || type == "body" || type == "obj" || type == "subTitle") return "body";
    return type;
}

char32_t firstCode(std::string_view text) {
    if (text.empty()) return 0;
    const auto lead = static_cast<unsigned char>(text[0]);
    if (lead < 0x80 || text.size() < 2) return lead;
    if (lead < 0xE0) return static_cast<char32_t>((lead & 31u) << 6 | (static_cast<unsigned char>(text[1]) & 63u));
    if (text.size() < 3) return 0x2022;
    return static_cast<char32_t>((lead & 15u) << 12 | (static_cast<unsigned char>(text[1]) & 63u) << 6 | (static_cast<unsigned char>(text[2]) & 63u));
}

std::string bulletText(std::string_view text, std::string_view font) {
    if (!font.starts_with("Wingdings") && font != "Symbol") return std::string(text);
    char32_t code = firstCode(text);
    if (code >= 0xF000 && code <= 0xF0FF) code -= 0xF000;
    if (font == "Symbol") return utf8(code == 0xB7 ? 0x2022 : code < 0x80 ? code : 0x2022);
    switch (code) {
    case 0xA7: return utf8(0x25AA);
    case 0xD8: return utf8(0x27A2);
    case 0xFC: return utf8(0x2713);
    case 0x71: return utf8(0x2751);
    case 0x76: return utf8(0x2756);
    case 0x6C: return utf8(0x25CF);
    case 0x6E: return utf8(0x25A0);
    case 0xA8: return utf8(0x25FB);
    case 0xE0: return utf8(0x2192);
    default: return utf8(0x2022);
    }
}

struct Relation {
    std::string target, type;
    bool external = false;
};

struct Part {
    std::string path, folder;
    std::map<std::string, Relation, std::less<>> relations;
    XmlNode root;

    const Relation* find(std::string_view id) const {
        const auto found = relations.find(id);
        return found == relations.end() ? nullptr : &found->second;
    }
};

struct Paint {
    std::uint32_t color = 0;
    double alpha = 1;
};

struct Bullet {
    enum class Kind { None, Character, Number };

    Kind kind = Kind::None;
    std::string text, scheme;
    int start = 1;
};

struct Spacing {
    double amount = 0;
    bool percent = false;
};

struct RunProps {
    std::optional<double> size;
    std::optional<bool> bold, italic, underline, strike, smallCaps;
    std::optional<Script> script;
    std::optional<std::uint32_t> color, background;
    std::optional<std::string> font;

    void apply(const RunProps& next) {
        const auto take = [](auto& own, const auto& other) { if (other) own = other; };
        take(size, next.size);
        take(bold, next.bold);
        take(italic, next.italic);
        take(underline, next.underline);
        take(strike, next.strike);
        take(smallCaps, next.smallCaps);
        take(script, next.script);
        take(color, next.color);
        take(background, next.background);
        take(font, next.font);
    }
};

struct ParaProps {
    std::optional<Align> align;
    std::optional<double> margin, indent;
    std::optional<Spacing> before, after, line;
    std::optional<Bullet> bullet;
    std::optional<std::optional<std::uint32_t>> bulletColor;
    std::optional<std::string> bulletFont;
    RunProps run;

    void apply(const ParaProps& next) {
        const auto take = [](auto& own, const auto& other) { if (other) own = other; };
        take(align, next.align);
        take(margin, next.margin);
        take(indent, next.indent);
        take(before, next.before);
        take(after, next.after);
        take(line, next.line);
        take(bullet, next.bullet);
        take(bulletColor, next.bulletColor);
        take(bulletFont, next.bulletFont);
        run.apply(next.run);
    }
};

using Levels = std::array<ParaProps, 9>;

void applyLevels(Levels& levels, const Levels& next) {
    for (std::size_t at = 0; at < levels.size(); ++at) levels[at].apply(next[at]);
}

struct BodyProps {
    std::array<std::optional<double>, 4> inset;
    std::optional<Align> anchor;
    std::optional<bool> wrap;
    std::optional<double> fontScale, lineReduction;

    void apply(const BodyProps& next) {
        for (std::size_t at = 0; at < inset.size(); ++at) {
            if (next.inset[at]) inset[at] = next.inset[at];
        }
        if (next.anchor) anchor = next.anchor;
        if (next.wrap) wrap = next.wrap;
        if (next.fontScale) fontScale = next.fontScale;
        if (next.lineReduction) lineReduction = next.lineReduction;
    }
};

struct Theme {
    std::map<std::string, std::uint32_t, std::less<>> colors{{"dk1", 0x000000}, {"lt1", 0xFFFFFF}, {"dk2", 0x44546A}, {"lt2", 0xE7E6E6},
        {"accent1", 0x4472C4}, {"accent2", 0xED7D31}, {"accent3", 0xA5A5A5}, {"accent4", 0xFFC000}, {"accent5", 0x5B9BD5},
        {"accent6", 0x70AD47}, {"hlink", 0x0563C1}, {"folHlink", 0x954F72}};
    std::string major = "Calibri Light", minor = "Calibri";
    std::vector<double> lines;
};

struct Placeholder {
    std::string type, index;
    const XmlNode* node = nullptr;
};

struct Layer {
    Part part;
    bool master = false, showMasterShapes = true;
    Layer* parent = nullptr;
    std::vector<Placeholder> placeholders;
    std::map<std::string, std::string, std::less<>> colorMap;
    Theme theme;
    Levels title, body, other;
};

struct Transform {
    double x = 0, y = 0, scaleX = 1, scaleY = 1;
};

struct Box {
    double x = 0, y = 0, width = 0, height = 0, rotation = 0;
    bool flipH = false, flipV = false, found = false;
};

const XmlNode* placeholderOf(const XmlNode& shape) {
    for (const auto& item : shape.children) {
        if (item.kind == XmlNode::Kind::Element && item.localName().starts_with("nv")) return sub(item.child("nvPr"), "ph");
    }
    return nullptr;
}

const XmlNode* nonVisual(const XmlNode& shape) {
    for (const auto& item : shape.children) {
        if (item.kind == XmlNode::Kind::Element && item.localName().starts_with("nv")) return item.child("cNvPr");
    }
    return nullptr;
}

const XmlNode* shapeTree(const XmlNode& root) {
    return sub(root.child("cSld"), "spTree");
}

const XmlNode* match(const std::vector<Placeholder>& list, std::string_view type, std::string_view index) {
    if (!index.empty()) {
        for (const auto& item : list) {
            if (item.index == index) return item.node;
        }
    }
    for (const auto& item : list) {
        if (!type.empty() && item.type == type) return item.node;
    }
    for (const auto& item : list) {
        if (family(item.type) == family(type)) return item.node;
    }
    return nullptr;
}

Box box(const XmlNode* xfrm) {
    Box result;
    const auto* offset = sub(xfrm, "off");
    const auto* extent = sub(xfrm, "ext");
    if (!offset || !extent) return result;
    result.found = true;
    result.x = emu(offset, "x").value_or(0);
    result.y = emu(offset, "y").value_or(0);
    result.width = std::clamp(emu(extent, "cx").value_or(0), 0.0, 1e5);
    result.height = std::clamp(emu(extent, "cy").value_or(0), 0.0, 1e5);
    result.rotation = number(attribute(xfrm, "rot")).value_or(0) / 60000;
    result.flipH = flag(attribute(xfrm, "flipH"));
    result.flipV = flag(attribute(xfrm, "flipV"));
    return result;
}

void place(SlideShape& shape, const Box& frame, const Transform& transform) {
    shape.xPt = transform.x + frame.x * transform.scaleX;
    shape.yPt = transform.y + frame.y * transform.scaleY;
    shape.widthPt = std::max(0.0, frame.width * transform.scaleX);
    shape.heightPt = std::max(0.0, frame.height * transform.scaleY);
    shape.rotation = frame.rotation;
    shape.flipH = frame.flipH;
    shape.flipV = frame.flipV;
}

void describe(const XmlNode& node, SlideShape& shape) {
    const auto* properties = nonVisual(node);
    shape.name = std::string(attribute(properties, "name"));
    shape.description = std::string(attribute(properties, "descr"));
}

std::optional<Spacing> spacing(const XmlNode& node) {
    if (const auto* percent = node.child("spcPct")) {
        if (const auto value = number(attribute(percent, "val"))) return Spacing{std::clamp(*value / 100000, 0.0, 10.0), true};
    }
    if (const auto* points = node.child("spcPts")) {
        if (const auto value = number(attribute(points, "val"))) return Spacing{std::clamp(*value / 100, 0.0, 2000.0), false};
    }
    return {};
}

std::optional<std::uint32_t> presetColor(std::string_view name) {
    static const std::map<std::string_view, std::uint32_t> colors{{"black", 0x000000}, {"white", 0xFFFFFF}, {"red", 0xFF0000},
        {"green", 0x008000}, {"blue", 0x0000FF}, {"yellow", 0xFFFF00}, {"gray", 0x808080}, {"grey", 0x808080}, {"orange", 0xFFA500},
        {"purple", 0x800080}, {"cyan", 0x00FFFF}, {"magenta", 0xFF00FF}, {"ltGray", 0xD3D3D3}, {"dkGray", 0xA9A9A9}, {"navy", 0x000080}};
    const auto found = colors.find(name);
    return found == colors.end() ? std::nullopt : std::optional(found->second);
}

class Reader {
public:
    explicit Reader(Package& package) : package_(package), presentation_(package.presentation()) {
        theme_ = &fallbackTheme_;
    }

    void read() {
        std::string main;
        for (const auto& entry : relations("")) {
            if (!entry.second.external && entry.second.type.ends_with("/officeDocument")) main = entry.second.target;
        }
        if (main.empty()) main = "ppt/presentation.xml";
        if (!package_.has(main)) throw Failure{{"error.documents.not_slides", {}}};
        const Part deck = loadPart(main);
        for (const auto& entry : deck.relations) {
            if (!entry.second.external && entry.second.type.ends_with("/tableStyles") && package_.has(entry.second.target)) tableStyles_ = package_.xml(entry.second.target);
        }
        if (deck.root.localName() != "presentation") throw Failure{{"error.documents.not_slides", {}}};
        const auto* size = deck.root.child("sldSz");
        presentation_.widthPt = std::clamp(emu(size, "cx").value_or(720), 36.0, 4000.0);
        presentation_.heightPt = std::clamp(emu(size, "cy").value_or(540), 36.0, 4000.0);
        const auto* defaults = deck.root.child("defaultTextStyle");
        defaults_ = readLevels(defaults);
        presentation_.language = std::string(attribute(sub(sub(defaults, "defPPr"), "defRPr"), "lang"));
        readProperties();
        const auto* list = deck.root.child("sldIdLst");
        if (!list) return;
        for (const auto& item : list->children) {
            if (!element(item, "sldId")) continue;
            const auto* target = deck.find(relation(item, "id"));
            if (!target || target->external || !package_.has(target->target)) continue;
            if (presentation_.slides.size() >= package_.options().maxSlides) {
                presentation_.notice("notice.documents.slides_limit");
                break;
            }
            package_.checkStop();
            readSlide(target->target);
        }
    }

private:
    std::map<std::string, Relation, std::less<>> relations(std::string_view path) {
        const auto folder = folderOf(path);
        const auto file = folder + "_rels/" + std::string(path.substr(folder.size())) + ".rels";
        std::map<std::string, Relation, std::less<>> result;
        if (!package_.has(file)) return result;
        const auto root = package_.xml(file);
        for (const auto& item : root.children) {
            if (!element(item, "Relationship")) continue;
            Relation entry;
            entry.type = std::string(attribute(&item, "Type"));
            entry.external = attribute(&item, "TargetMode") == "External";
            entry.target = entry.external ? std::string(attribute(&item, "Target")) : resolvePath(folder, attribute(&item, "Target"));
            result.emplace(std::string(attribute(&item, "Id")), std::move(entry));
        }
        return result;
    }

    Part loadPart(const std::string& path) {
        Part result;
        result.path = path;
        result.folder = folderOf(path);
        result.relations = relations(path);
        result.root = package_.xml(path);
        return result;
    }

    void readProperties() {
        if (!package_.has("docProps/core.xml")) return;
        const auto core = package_.xml("docProps/core.xml");
        if (const auto* title = core.child("title")) presentation_.title = title->textContent();
        if (const auto* creator = core.child("creator")) presentation_.author = creator->textContent();
    }

    void collectPlaceholders(const XmlNode& tree, std::vector<Placeholder>& out, std::size_t depth) {
        package_.checkDepth(depth);
        for (const auto& item : tree.children) {
            if (item.kind != XmlNode::Kind::Element) continue;
            if (item.localName() == "grpSp") {
                collectPlaceholders(item, out, depth + 1);
                continue;
            }
            if (const auto* ph = placeholderOf(item)) out.push_back({std::string(attribute(ph, "type")), std::string(attribute(ph, "idx")), &item});
        }
    }

    void readTheme(Theme& theme, const std::string& path) {
        if (!package_.has(path)) return;
        const auto root = package_.xml(path);
        const auto* elements = root.child("themeElements");
        if (const auto* scheme = sub(elements, "clrScheme")) {
            for (const auto& item : scheme->children) {
                if (item.kind != XmlNode::Kind::Element) continue;
                for (const auto& value : item.children) {
                    std::optional<std::uint32_t> found;
                    if (element(value, "srgbClr")) found = hexColor(attribute(&value, "val"));
                    else if (element(value, "sysClr")) found = hexColor(attribute(&value, "lastClr"));
                    if (found) theme.colors[std::string(item.localName())] = *found;
                }
            }
        }
        const auto* fonts = sub(elements, "fontScheme");
        if (const auto face = attribute(sub(sub(fonts, "majorFont"), "latin"), "typeface"); !face.empty()) theme.major = std::string(face);
        if (const auto face = attribute(sub(sub(fonts, "minorFont"), "latin"), "typeface"); !face.empty()) theme.minor = std::string(face);
        if (const auto* styles = sub(sub(elements, "fmtScheme"), "lnStyleLst")) {
            for (const auto& item : styles->children) {
                if (element(item, "ln")) theme.lines.push_back(emu(&item, "w").value_or(0.75));
            }
        }
    }

    Layer& getLayer(const std::string& path, bool master) {
        if (const auto found = layers_.find(path); found != layers_.end()) return *found->second;
        auto& made = *layers_.emplace(path, std::make_unique<Layer>()).first->second;
        made.part = loadPart(path);
        made.master = master;
        made.showMasterShapes = attribute(&made.part.root, "showMasterSp") != "0";
        if (const auto* tree = shapeTree(made.part.root)) collectPlaceholders(*tree, made.placeholders, 0);
        if (master) {
            for (const auto& entry : made.part.relations) {
                if (!entry.second.external && entry.second.type.ends_with("/theme")) readTheme(made.theme, entry.second.target);
            }
            if (const auto* map = made.part.root.child("clrMap")) {
                for (const auto& item : map->attributes) made.colorMap[std::string(item.localName())] = item.value;
            }
            const auto* styles = made.part.root.child("txStyles");
            const Theme* saved = theme_;
            const auto* savedMap = colorMap_;
            theme_ = &made.theme;
            colorMap_ = &made.colorMap;
            made.title = readLevels(sub(styles, "titleStyle"));
            made.body = readLevels(sub(styles, "bodyStyle"));
            made.other = readLevels(sub(styles, "otherStyle"));
            theme_ = saved;
            colorMap_ = savedMap;
        } else {
            for (const auto& entry : made.part.relations) {
                if (!entry.second.external && entry.second.type.ends_with("/slideMaster") && package_.has(entry.second.target)) {
                    made.parent = &getLayer(entry.second.target, true);
                    break;
                }
            }
        }
        return made;
    }

    std::uint32_t schemeColor(std::string_view name) const {
        std::string key(name);
        if (key == "phClr") return placeholderColor_;
        const auto mapped = colorMap_ ? colorMap_->find(key) : decltype(colorMap_->end()){};
        if (colorMap_ && mapped != colorMap_->end()) key = mapped->second;
        else if (key == "bg1") key = "lt1";
        else if (key == "tx1") key = "dk1";
        else if (key == "bg2") key = "lt2";
        else if (key == "tx2") key = "dk2";
        const auto found = theme_->colors.find(key);
        return found == theme_->colors.end() ? 0 : found->second;
    }

    std::optional<Paint> readPaint(const XmlNode* holder) const {
        if (!holder) return {};
        for (const auto& item : holder->children) {
            if (item.kind != XmlNode::Kind::Element) continue;
            const auto name = item.localName();
            std::optional<std::uint32_t> base;
            if (name == "srgbClr") base = hexColor(attribute(&item, "val"));
            else if (name == "schemeClr") base = schemeColor(attribute(&item, "val"));
            else if (name == "sysClr") base = hexColor(attribute(&item, "lastClr")).value_or(attribute(&item, "val") == "window" ? 0xFFFFFFu : 0u);
            else if (name == "prstClr") base = presetColor(attribute(&item, "val"));
            else if (name == "scrgbClr") {
                const auto part = [&](std::string_view channel) {
                    return static_cast<std::uint32_t>(std::lround(std::clamp(number(attribute(&item, channel)).value_or(0) / 100000, 0.0, 1.0) * 255));
                };
                base = part("r") << 16 | part("g") << 8 | part("b");
            } else continue;
            Paint result{base.value_or(0u), 1};
            double mod = 1, off = 0;
            for (const auto& change : item.children) {
                if (change.kind != XmlNode::Kind::Element) continue;
                const double amount = number(attribute(&change, "val")).value_or(100000) / 100000;
                const auto kind = change.localName();
                if (kind == "lumMod") mod = amount;
                else if (kind == "lumOff") off = amount;
                else if (kind == "tint") result.color = mix(result.color, 0xFFFFFF, 1 - amount);
                else if (kind == "shade") result.color = mix(result.color, 0, 1 - amount);
                else if (kind == "alpha") result.alpha = std::clamp(amount, 0.0, 1.0);
            }
            if (mod != 1 || off != 0) result.color = luminance(result.color, mod, off);
            return result;
        }
        return {};
    }

    std::optional<std::size_t> readBlip(const XmlNode& fill) {
        const auto* image = fill.child("blip");
        if (!image) return {};
        const auto embed = relation(*image, "embed");
        if (embed.empty()) {
            if (!relation(*image, "link").empty()) presentation_.notice("notice.documents.external_picture");
            return {};
        }
        const auto* target = current_->find(embed);
        if (!target) return {};
        if (target->external) {
            presentation_.notice("notice.documents.external_picture");
            return {};
        }
        return package_.picture(target->target);
    }

    std::optional<SlideFill> readFill(const XmlNode* properties) {
        if (!properties) return {};
        for (const auto& item : properties->children) {
            if (item.kind != XmlNode::Kind::Element) continue;
            const auto name = item.localName();
            if (name == "noFill") return SlideFill{};
            if (name == "solidFill" || name == "pattFill" || name == "gradFill") {
                const XmlNode* holder = &item;
                if (name == "pattFill") holder = item.child("fgClr");
                if (name == "gradFill") holder = sub(item.child("gsLst"), "gs");
                const auto value = readPaint(holder);
                if (!value) return SlideFill{};
                return SlideFill{SlideFill::Kind::Solid, value->color, value->alpha, 0};
            }
            if (name == "blipFill") {
                const auto index = readBlip(item);
                if (!index) return SlideFill{};
                SlideFill result;
                result.kind = SlideFill::Kind::Picture;
                result.picture = *index;
                return result;
            }
        }
        return {};
    }

    std::optional<SlideFill> referenceFill(const XmlNode* reference) const {
        if (!reference || number(attribute(reference, "idx")).value_or(0) <= 0) return {};
        const auto value = readPaint(reference);
        if (!value) return {};
        return SlideFill{SlideFill::Kind::Solid, value->color, value->alpha, 0};
    }

    SlideLine readLine(const XmlNode* ln, const XmlNode* reference) const {
        SlideLine result;
        std::optional<Paint> referencePaint;
        double referenceWidth = 0;
        if (reference) {
            const auto index = static_cast<std::size_t>(std::clamp(number(attribute(reference, "idx")).value_or(0), 0.0, 100.0));
            if (index > 0) {
                referenceWidth = index <= theme_->lines.size() ? theme_->lines[index - 1] : 0.75;
                referencePaint = readPaint(reference);
            }
        }
        if (!ln) {
            if (referenceWidth > 0 && referencePaint) {
                result.widthPt = referenceWidth;
                result.color = referencePaint->color;
                result.alpha = referencePaint->alpha;
            }
            return result;
        }
        if (ln->child("noFill")) return result;
        std::optional<Paint> own;
        if (const auto* solid = ln->child("solidFill")) own = readPaint(solid);
        else if (const auto* gradient = ln->child("gradFill")) own = readPaint(sub(gradient->child("gsLst"), "gs"));
        if (!own) own = referencePaint;
        if (!own) return result;
        result.widthPt = std::clamp(emu(ln, "w").value_or(referenceWidth > 0 ? referenceWidth : 0.75), 0.0, 500.0);
        result.color = own->color;
        result.alpha = own->alpha;
        const auto dash = attribute(ln->child("prstDash"), "val");
        result.dashed = !dash.empty() && dash != "solid";
        const auto pointed = [&](std::string_view end) {
            const auto type = attribute(ln->child(end), "type");
            return !type.empty() && type != "none";
        };
        result.startArrow = pointed("headEnd");
        result.endArrow = pointed("tailEnd");
        return result;
    }

    std::string themeFont(std::string_view face) const {
        if (face.starts_with("+mj")) return theme_->major;
        if (face.starts_with("+mn")) return theme_->minor;
        return std::string(face);
    }

    RunProps runProps(const XmlNode* node) const {
        RunProps result;
        if (!node) return result;
        if (const auto value = number(attribute(node, "sz"))) result.size = std::clamp(*value / 100, 1.0, 4000.0);
        if (const auto value = attribute(node, "b"); !value.empty()) result.bold = flag(value);
        if (const auto value = attribute(node, "i"); !value.empty()) result.italic = flag(value);
        if (const auto value = attribute(node, "u"); !value.empty()) result.underline = value != "none";
        if (const auto value = attribute(node, "strike"); !value.empty()) result.strike = value != "noStrike";
        if (const auto value = number(attribute(node, "baseline"))) {
            result.script = *value > 0 ? Script::Superscript : *value < 0 ? Script::Subscript : Script::None;
        }
        if (const auto value = attribute(node, "cap"); !value.empty()) result.smallCaps = value == "small";
        for (const auto& item : node->children) {
            if (item.kind != XmlNode::Kind::Element) continue;
            const auto name = item.localName();
            if (name == "solidFill") {
                if (const auto value = readPaint(&item)) result.color = value->color;
            } else if (name == "gradFill") {
                if (const auto value = readPaint(sub(item.child("gsLst"), "gs"))) result.color = value->color;
            } else if (name == "highlight") {
                if (const auto value = readPaint(&item)) result.background = value->color;
            } else if (name == "latin") {
                if (const auto face = attribute(&item, "typeface"); !face.empty()) result.font = themeFont(face);
            }
        }
        return result;
    }

    ParaProps paragraphProps(const XmlNode* node) const {
        ParaProps result;
        if (!node) return result;
        const auto align = attribute(node, "algn");
        if (align == "l") result.align = Align::Start;
        else if (align == "ctr") result.align = Align::Center;
        else if (align == "r") result.align = Align::End;
        else if (align == "just" || align == "dist" || align == "justLow" || align == "thaiDist") result.align = Align::Justify;
        if (const auto value = emu(node, "marL")) result.margin = std::clamp(*value, 0.0, 4000.0);
        if (const auto value = emu(node, "indent")) result.indent = std::clamp(*value, -4000.0, 4000.0);
        for (const auto& item : node->children) {
            if (item.kind != XmlNode::Kind::Element) continue;
            const auto name = item.localName();
            if (name == "lnSpc") result.line = spacing(item);
            else if (name == "spcBef") result.before = spacing(item);
            else if (name == "spcAft") result.after = spacing(item);
            else if (name == "buNone") result.bullet = Bullet{};
            else if (name == "buChar") result.bullet = Bullet{Bullet::Kind::Character, std::string(attribute(&item, "char")), {}, 1};
            else if (name == "buAutoNum") {
                const int start = static_cast<int>(std::clamp(number(attribute(&item, "startAt")).value_or(1), 1.0, 32767.0));
                result.bullet = Bullet{Bullet::Kind::Number, {}, std::string(attribute(&item, "type")), start};
            } else if (name == "buClr") {
                if (const auto value = readPaint(&item)) result.bulletColor = std::optional<std::uint32_t>(value->color);
            } else if (name == "buClrTx") result.bulletColor = std::optional<std::uint32_t>{};
            else if (name == "buFont") result.bulletFont = std::string(attribute(&item, "typeface"));
            else if (name == "buFontTx") result.bulletFont = std::string{};
            else if (name == "defRPr") result.run = runProps(&item);
        }
        return result;
    }

    Levels readLevels(const XmlNode* list) const {
        Levels result;
        if (!list) return result;
        if (const auto* all = list->child("defPPr")) {
            for (auto& level : result) level = paragraphProps(all);
        }
        for (std::size_t at = 0; at < result.size(); ++at) {
            if (const auto* node = list->child(std::format("lvl{}pPr", at + 1))) result[at].apply(paragraphProps(node));
        }
        return result;
    }

    static BodyProps bodyProps(const XmlNode* node) {
        BodyProps result;
        if (!node) return result;
        const std::array<std::string_view, 4> names{"tIns", "rIns", "bIns", "lIns"};
        for (std::size_t at = 0; at < names.size(); ++at) {
            if (const auto value = emu(node, names[at])) result.inset[at] = std::clamp(*value, 0.0, 1000.0);
        }
        const auto anchor = attribute(node, "anchor");
        if (anchor == "t") result.anchor = Align::Start;
        else if (anchor == "ctr") result.anchor = Align::Center;
        else if (anchor == "b") result.anchor = Align::End;
        const auto wrap = attribute(node, "wrap");
        if (wrap == "none") result.wrap = false;
        else if (wrap == "square") result.wrap = true;
        if (const auto* fit = node->child("normAutofit")) {
            result.fontScale = number(attribute(fit, "fontScale")).value_or(100000) / 100000;
            result.lineReduction = number(attribute(fit, "lnSpcReduction")).value_or(0) / 100000;
        } else if (node->child("noAutofit") || node->child("spAutoFit")) {
            result.fontScale = 1;
            result.lineReduction = 0;
        }
        return result;
    }

    static TextStyle makeStyle(const RunProps& props, const TextStyle& fallback) {
        TextStyle result = fallback;
        if (props.size) result.sizePt = *props.size;
        if (props.bold) result.bold = *props.bold;
        if (props.italic) result.italic = *props.italic;
        if (props.underline) result.underline = *props.underline;
        if (props.strike) result.strike = *props.strike;
        if (props.smallCaps) result.smallCaps = *props.smallCaps;
        if (props.script) result.script = *props.script;
        if (props.color) result.color = *props.color;
        if (props.background) result.background = *props.background;
        if (props.font && !props.font->empty()) result.font = *props.font;
        return result;
    }

    std::string readLink(const XmlNode& click) const {
        const auto* target = current_->find(relation(click, "id"));
        if (target && target->external && safeLink(target->target)) return target->target;
        return {};
    }

    std::vector<SlideParagraph> readText(const XmlNode& body, const Levels& levels, const TextStyle& fallback) {
        std::vector<SlideParagraph> result;
        std::array<int, 9> counters{};
        std::array<std::string, 9> schemes;
        for (const auto& item : body.children) {
            if (!element(item, "p")) continue;
            const auto* properties = item.child("pPr");
            const int level = static_cast<int>(std::clamp(number(attribute(properties, "lvl")).value_or(0), 0.0, 8.0));
            const auto at = static_cast<std::size_t>(level);
            ParaProps props = levels[at];
            props.apply(paragraphProps(properties));
            SlideParagraph paragraph;
            paragraph.level = level;
            paragraph.align = props.align.value_or(Align::Start);
            paragraph.marginPt = props.margin.value_or(0);
            paragraph.indentPt = props.indent.value_or(0);
            paragraph.base = makeStyle(props.run, fallback);
            for (const auto& piece : item.children) {
                if (piece.kind != XmlNode::Kind::Element) continue;
                const auto kind = piece.localName();
                if (kind != "r" && kind != "br" && kind != "fld") continue;
                if (!package_.countRun()) break;
                RunProps own = props.run;
                const auto* runProperties = piece.child("rPr");
                own.apply(runProps(runProperties));
                SlideRun run;
                run.style = makeStyle(own, fallback);
                if (kind == "br") run.lineBreak = true;
                else {
                    const auto* content = piece.child("t");
                    run.text = content ? content->textContent() : std::string{};
                    if (kind == "fld" && attribute(&piece, "type") == "slidenum") run.text = std::to_string(presentation_.slides.size() + 1);
                }
                if (const auto* click = sub(runProperties, "hlinkClick")) run.link = readLink(*click);
                paragraph.runs.push_back(std::move(run));
            }
            if (paragraph.runs.empty()) {
                if (const auto* end = item.child("endParaRPr")) {
                    RunProps last = props.run;
                    last.apply(runProps(end));
                    paragraph.base = makeStyle(last, fallback);
                }
            }
            const bool filled = std::ranges::any_of(paragraph.runs, [](const SlideRun& run) { return !run.text.empty(); });
            for (std::size_t deeper = at + 1; deeper < counters.size(); ++deeper) counters[deeper] = 0;
            const Bullet bullet = props.bullet.value_or(Bullet{});
            if (bullet.kind == Bullet::Kind::Character && filled) paragraph.bullet = bulletText(bullet.text, props.bulletFont.value_or(std::string{}));
            if (bullet.kind == Bullet::Kind::Number) {
                if (schemes[at] != bullet.scheme) {
                    schemes[at] = bullet.scheme;
                    counters[at] = 0;
                }
                if (filled) {
                    counters[at] = counters[at] == 0 ? bullet.start : counters[at] + 1;
                    paragraph.bullet = numberText(counters[at], bullet.scheme.empty() ? "arabicPeriod" : bullet.scheme);
                    paragraph.numbered = true;
                }
            } else counters[at] = 0;
            if (props.bulletColor && *props.bulletColor) paragraph.bulletColor = **props.bulletColor;
            const double size = paragraph.base.sizePt > 0 ? paragraph.base.sizePt : 18;
            const auto points = [&](const std::optional<Spacing>& value) {
                return !value ? 0.0 : value->percent ? value->amount * size * 1.2 : value->amount;
            };
            paragraph.beforePt = points(props.before);
            paragraph.afterPt = points(props.after);
            if (props.line) paragraph.lineFactor = props.line->percent ? props.line->amount : props.line->amount / (size * 1.2);
            result.push_back(std::move(paragraph));
        }
        return result;
    }

    TextStyle fallbackStyle(const XmlNode* style) const {
        TextStyle result;
        result.sizePt = 18;
        result.font = theme_->minor;
        result.color = schemeColor("tx1");
        if (const auto* font = sub(style, "fontRef")) {
            if (const auto value = readPaint(font)) result.color = value->color;
            if (attribute(font, "idx") == "major") result.font = theme_->major;
        }
        return result;
    }

    std::vector<const XmlNode*> sourcesOf(const XmlNode& node, std::string& type) const {
        std::vector<const XmlNode*> result;
        const auto* ph = placeholderOf(node);
        if (!ph) return result;
        type = std::string(attribute(ph, "type"));
        const XmlNode* fromLayout = layout_ && slideLevel_ ? match(layout_->placeholders, type, attribute(ph, "idx")) : nullptr;
        if (type.empty() && fromLayout) type = std::string(attribute(placeholderOf(*fromLayout), "type"));
        if (type.empty()) type = "body";
        if (const XmlNode* fromMaster = master_ ? match(master_->placeholders, type, {}) : nullptr) result.push_back(fromMaster);
        if (fromLayout) result.push_back(fromLayout);
        return result;
    }

    const Levels& categoryLevels(bool placeholder, std::string_view type) const {
        static const Levels empty;
        if (!master_) return empty;
        if (!placeholder) return master_->other;
        const auto kind = family(type);
        return kind == "title" ? master_->title : kind == "body" ? master_->body : master_->other;
    }

    static void readGeometry(const XmlNode& geometry, SlideShape& shape) {
        shape.geometry = std::string(attribute(&geometry, "prst"));
        const auto* guide = sub(geometry.child("avLst"), "gd");
        const auto formula = attribute(guide, "fmla");
        if (shape.geometry == "roundRect" && formula.starts_with("val ")) {
            shape.corner = std::clamp(number(formula.substr(4)).value_or(16667) / 100000, 0.0, 0.5);
        }
    }

    void readShape(const XmlNode& node, std::vector<SlideShape>& out, const Transform& transform) {
        std::string type;
        const auto sources = sourcesOf(node, type);
        const bool placeholder = placeholderOf(node) != nullptr;
        SlideShape result;
        describe(node, result);
        if (placeholder) result.placeholder = type;
        std::vector<const XmlNode*> chain{node.child("spPr")};
        for (auto source = sources.rbegin(); source != sources.rend(); ++source) chain.push_back(sub(*source, "spPr"));
        Box frame;
        for (const auto* item : chain) {
            frame = box(sub(item, "xfrm"));
            if (frame.found) break;
        }
        place(result, frame, transform);
        for (const auto* item : chain) {
            if (const auto* geometry = sub(item, "prstGeom")) {
                readGeometry(*geometry, result);
                break;
            }
            if (sub(item, "custGeom")) {
                presentation_.notice("notice.documents.shapes");
                break;
            }
        }
        if (result.geometry.empty()) result.geometry = "rect";
        const auto* style = node.child("style");
        std::optional<SlideFill> filled;
        for (const auto* item : chain) {
            filled = readFill(item);
            if (filled) break;
        }
        if (!filled) filled = referenceFill(sub(style, "fillRef"));
        result.fill = filled.value_or(SlideFill{});
        const XmlNode* ln = nullptr;
        for (const auto* item : chain) {
            ln = sub(item, "ln");
            if (ln) break;
        }
        result.line = readLine(ln, sub(style, "lnRef"));
        if (node.localName() == "cxnSp" && result.geometry == "rect") result.geometry = "line";
        const auto* body = node.child("txBody");
        BodyProps bodyProperties;
        for (const auto* source : sources) bodyProperties.apply(bodyProps(sub(source->child("txBody"), "bodyPr")));
        if (body) bodyProperties.apply(bodyProps(body->child("bodyPr")));
        for (std::size_t at = 0; at < result.insetPt.size(); ++at) {
            if (bodyProperties.inset[at]) result.insetPt[at] = *bodyProperties.inset[at];
        }
        result.vertical = bodyProperties.anchor.value_or(placeholder && family(type) == "title" ? Align::Center : Align::Start);
        result.wrap = bodyProperties.wrap.value_or(true);
        result.fontScale = std::clamp(bodyProperties.fontScale.value_or(1), 0.05, 1.0);
        result.lineReduction = std::clamp(bodyProperties.lineReduction.value_or(0), 0.0, 0.9);
        if (body) {
            Levels levels = defaults_;
            applyLevels(levels, categoryLevels(placeholder, type));
            for (const auto* source : sources) applyLevels(levels, readLevels(sub(source->child("txBody"), "lstStyle")));
            applyLevels(levels, readLevels(body->child("lstStyle")));
            result.paragraphs = readText(*body, levels, fallbackStyle(style));
        }
        if (placeholder && family(type) == "title" && title_.empty()) title_ = plain(result.paragraphs);
        const bool visible = result.fill.kind != SlideFill::Kind::None || result.line.widthPt > 0 || hasText(result.paragraphs);
        if (visible) out.push_back(std::move(result));
    }

    void readPicture(const XmlNode& node, std::vector<SlideShape>& out, const Transform& transform) {
        std::string type;
        const auto sources = sourcesOf(node, type);
        SlideShape result;
        result.kind = SlideShape::Kind::Picture;
        describe(node, result);
        std::vector<const XmlNode*> chain{node.child("spPr")};
        for (auto source = sources.rbegin(); source != sources.rend(); ++source) chain.push_back(sub(*source, "spPr"));
        Box frame;
        for (const auto* item : chain) {
            frame = box(sub(item, "xfrm"));
            if (frame.found) break;
        }
        place(result, frame, transform);
        if (const auto* geometry = sub(node.child("spPr"), "prstGeom")) readGeometry(*geometry, result);
        result.line = readLine(sub(node.child("spPr"), "ln"), sub(node.child("style"), "lnRef"));
        const auto* media = sub(node.child("nvPicPr"), "nvPr");
        if (sub(media, "videoFile") || sub(media, "audioFile")) presentation_.notice("notice.documents.media");
        const auto* fill = node.child("blipFill");
        if (!fill) return;
        const auto index = readBlip(*fill);
        if (!index) return;
        result.picture = *index;
        if (const auto* source = fill->child("srcRect")) {
            const std::array<std::string_view, 4> names{"l", "t", "r", "b"};
            for (std::size_t at = 0; at < names.size(); ++at) result.crop[at] = std::clamp(number(attribute(source, names[at])).value_or(0) / 100000, -1.0, 0.99);
        }
        out.push_back(std::move(result));
    }

    SlideLine edge(const XmlNode* ln, const SlideLine& fallback) const {
        if (!ln) return fallback;
        if (ln->child("noFill")) return SlideLine{};
        SlideLine result = readLine(ln, nullptr);
        if (result.widthPt <= 0 && !ln->child("solidFill")) return fallback;
        return result;
    }

    struct TableLook {
        SlideFill whole;
        std::optional<SlideFill> first, band;
        SlideLine top, right, bottom, left, insideH, insideV;
        std::optional<std::uint32_t> text, firstText;
        bool firstBold = false;
    };

    std::optional<SlideFill> regionFill(const XmlNode* region) {
        const auto* style = sub(region, "tcStyle");
        if (auto fill = readFill(sub(style, "fill"))) return fill;
        return referenceFill(sub(style, "fillRef"));
    }

    TableLook tableLook(const XmlNode* properties) {
        TableLook look;
        const auto* named = sub(properties, "tableStyleId");
        if (!named) return look;
        const auto id = named->textContent();
        const XmlNode* style = nullptr;
        for (const auto& item : tableStyles_.children) {
            if (element(item, "tblStyle") && attribute(&item, "styleId") == id) style = &item;
        }
        const std::array<std::pair<std::string_view, SlideLine*>, 6> sides{{{"top", &look.top}, {"right", &look.right}, {"bottom", &look.bottom},
            {"left", &look.left}, {"insideH", &look.insideH}, {"insideV", &look.insideV}}};
        if (!style) {
            if (id == "{2D5ABB26-0587-4C30-8999-92F81FD0307C}") return look;
            const bool grid = id == "{5940675A-B579-460E-94D1-54222C63F5DA}";
            for (const auto& side : sides) *side.second = SlideLine{1, grid ? schemeColor("tx1") : schemeColor("lt1"), 1, false};
            if (grid) return look;
            const auto accent = schemeColor("accent1");
            look.whole = SlideFill{SlideFill::Kind::Solid, mix(accent, 0xFFFFFF, 0.8), 1, 0};
            look.band = SlideFill{SlideFill::Kind::Solid, mix(accent, 0xFFFFFF, 0.6), 1, 0};
            look.first = SlideFill{SlideFill::Kind::Solid, accent, 1, 0};
            look.firstText = schemeColor("lt1");
            look.firstBold = true;
            return look;
        }
        const auto* whole = style->child("wholeTbl");
        const auto* first = style->child("firstRow");
        const auto* borders = sub(sub(whole, "tcStyle"), "tcBdr");
        for (const auto& side : sides) {
            const auto* item = sub(borders, side.first);
            if (const auto* ln = sub(item, "ln")) *side.second = readLine(ln, nullptr);
            else if (const auto* reference = sub(item, "lnRef")) *side.second = readLine(nullptr, reference);
        }
        look.whole = regionFill(whole).value_or(SlideFill{});
        look.first = regionFill(first);
        look.band = regionFill(style->child("band1H"));
        if (const auto color = readPaint(sub(whole, "tcTxStyle"))) look.text = color->color;
        if (const auto color = readPaint(sub(first, "tcTxStyle"))) look.firstText = color->color;
        look.firstBold = attribute(sub(first, "tcTxStyle"), "b") == "on";
        return look;
    }

    void readTable(const XmlNode& table, const Box& frame, std::vector<SlideShape>& out, const Transform& transform) {
        SlideShape result;
        result.kind = SlideShape::Kind::Table;
        place(result, frame, transform);
        if (const auto* grid = table.child("tblGrid")) {
            for (const auto& item : grid->children) {
                if (element(item, "gridCol")) result.columnsPt.push_back(std::clamp(emu(&item, "w").value_or(72), 0.0, 1e5) * transform.scaleX);
            }
        }
        const auto* properties = table.child("tblPr");
        const TableLook look = tableLook(properties);
        const bool firstRow = flag(attribute(properties, "firstRow"));
        const bool banded = flag(attribute(properties, "bandRow"));
        const auto rowCount = static_cast<std::size_t>(std::ranges::count_if(table.children, [](const XmlNode& item) { return element(item, "tr"); }));
        Levels levels = defaults_;
        if (master_) applyLevels(levels, master_->other);
        std::size_t rowIndex = 0;
        for (const auto& item : table.children) {
            if (!element(item, "tr")) continue;
            SlideRow row;
            row.heightPt = std::clamp(emu(&item, "h").value_or(0), 0.0, 1e5) * transform.scaleY;
            const bool header = firstRow && rowIndex == 0;
            int columnIndex = -1;
            for (const auto& cellNode : item.children) {
                if (!element(cellNode, "tc")) continue;
                ++columnIndex;
                if (flag(attribute(&cellNode, "hMerge")) || flag(attribute(&cellNode, "vMerge"))) continue;
                if (!package_.countShape()) break;
                SlideCell cell;
                cell.columns = static_cast<int>(std::clamp(number(attribute(&cellNode, "gridSpan")).value_or(1), 1.0, 1000.0));
                cell.rows = static_cast<int>(std::clamp(number(attribute(&cellNode, "rowSpan")).value_or(1), 1.0, 1000.0));
                const auto* cellProperties = cellNode.child("tcPr");
                const std::array<std::string_view, 4> margins{"marT", "marR", "marB", "marL"};
                for (std::size_t at = 0; at < margins.size(); ++at) {
                    if (const auto value = emu(cellProperties, margins[at])) cell.insetPt[at] = std::clamp(*value, 0.0, 1000.0);
                }
                const auto anchor = attribute(cellProperties, "anchor");
                cell.vertical = anchor == "ctr" ? Align::Center : anchor == "b" ? Align::End : Align::Start;
                if (auto value = readFill(cellProperties)) cell.fill = *value;
                else {
                    const std::size_t band = firstRow ? rowIndex + 1 : rowIndex;
                    cell.fill = look.whole;
                    if (header && look.first) cell.fill = *look.first;
                    else if (!header && banded && band % 2 == 0 && look.band) cell.fill = *look.band;
                }
                const auto lastRow = rowIndex + static_cast<std::size_t>(cell.rows) >= rowCount;
                const auto lastColumn = static_cast<std::size_t>(columnIndex + cell.columns) >= result.columnsPt.size();
                const std::array<SlideLine, 4> around{rowIndex == 0 ? look.top : look.insideH, lastColumn ? look.right : look.insideV,
                    lastRow ? look.bottom : look.insideH, columnIndex == 0 ? look.left : look.insideV};
                const std::array<std::string_view, 4> edges{"lnT", "lnR", "lnB", "lnL"};
                for (std::size_t at = 0; at < edges.size(); ++at) cell.edges[at] = edge(sub(cellProperties, edges[at]), around[at]);
                TextStyle fallback = fallbackStyle(nullptr);
                if (look.text) fallback.color = *look.text;
                if (header && look.firstText) fallback.color = *look.firstText;
                if (header && look.firstBold) fallback.bold = true;
                if (const auto* body = cellNode.child("txBody")) cell.paragraphs = readText(*body, levels, fallback);
                row.cells.push_back(std::move(cell));
            }
            result.rows.push_back(std::move(row));
            ++rowIndex;
        }
        out.push_back(std::move(result));
    }

    static std::vector<std::string> chartPoints(const XmlNode* holder) {
        std::vector<std::string> values;
        if (!holder) return values;
        const std::function<void(const XmlNode&, std::size_t)> walk = [&](const XmlNode& node, std::size_t depth) {
            if (element(node, "pt")) {
                const auto at = static_cast<std::size_t>(std::clamp(number(attribute(&node, "idx")).value_or(0), 0.0, 200.0));
                if (values.size() <= at) values.resize(at + 1);
                if (const auto* value = node.child("v"); value && values[at].empty()) {
                    values[at] = value->textContent();
                    const auto amount = number(values[at]);
                    if (amount && values[at].size() > 6) values[at] = std::format("{:.6g}", *amount);
                }
                return;
            }
            if (depth < 8) for (const auto& child : node.children) walk(child, depth + 1);
        };
        walk(*holder, 0);
        return values;
    }

    bool readChart(const XmlNode& node, const Box& frame, std::vector<SlideShape>& out, const Transform& transform) {
        const auto* target = current_->find(relation(node, "id"));
        if (!target || target->external || !package_.has(target->target)) return false;
        const auto root = package_.xml(target->target);
        std::vector<std::vector<std::string>> columns(1);
        const std::function<void(const XmlNode&, std::size_t)> walk = [&](const XmlNode& item, std::size_t depth) {
            if (element(item, "ser")) {
                if (columns.size() > 12) return;
                const auto names = chartPoints(item.child("tx"));
                auto labels = chartPoints(item.child("cat") ? item.child("cat") : item.child("xVal"));
                auto values = chartPoints(item.child("val") ? item.child("val") : item.child("yVal"));
                if (values.empty()) return;
                if (columns.front().size() < labels.size() + 1) {
                    labels.insert(labels.begin(), std::string{});
                    columns.front() = std::move(labels);
                }
                values.insert(values.begin(), names.empty() ? std::to_string(columns.size()) : names.front());
                columns.push_back(std::move(values));
                return;
            }
            if (depth < 12) for (const auto& child : item.children) walk(child, depth + 1);
        };
        walk(root, 0);
        if (columns.size() < 2) return false;
        SlideShape result;
        result.kind = SlideShape::Kind::Table;
        place(result, frame, transform);
        std::size_t rows = 0;
        for (const auto& column : columns) rows = std::max(rows, column.size());
        const auto shown = std::min<std::size_t>(rows, 40);
        const double height = result.heightPt / static_cast<double>(shown), size = std::clamp(height * 0.55, 5.0, 14.0);
        result.columnsPt.assign(columns.size(), result.widthPt / static_cast<double>(columns.size()));
        for (std::size_t row = 0; row < shown; ++row) {
            SlideRow line;
            line.heightPt = height;
            for (const auto& column : columns) {
                if (!package_.countShape()) return false;
                SlideCell cell;
                cell.insetPt = {1, 4, 1, 4};
                cell.vertical = Align::Center;
                for (auto& side : cell.edges) side = SlideLine{0.5, 0xA0A0A0, 1, false};
                if (row == 0) cell.fill = SlideFill{SlideFill::Kind::Solid, mix(schemeColor("accent1"), 0xFFFFFF, 0.8), 1, 0};
                SlideParagraph paragraph;
                paragraph.base = fallbackStyle(nullptr);
                paragraph.base.sizePt = size;
                paragraph.base.bold = row == 0;
                if (row < column.size() && !column[row].empty()) paragraph.runs.push_back({column[row], paragraph.base, {}, false});
                cell.paragraphs.push_back(std::move(paragraph));
                line.cells.push_back(std::move(cell));
            }
            result.rows.push_back(std::move(line));
        }
        out.push_back(std::move(result));
        return true;
    }

    void readFrame(const XmlNode& node, std::vector<SlideShape>& out, const Transform& transform) {
        const auto* data = sub(node.child("graphic"), "graphicData");
        if (!data) return;
        const auto uri = attribute(data, "uri");
        if (const auto* table = data->child("tbl")) {
            readTable(*table, box(node.child("xfrm")), out, transform);
            return;
        }
        if (const auto* chart = data->child("chart"); chart && readChart(*chart, box(node.child("xfrm")), out, transform)) {
            presentation_.notice("notice.documents.chart_table");
            return;
        }
        if (uri.find("chart") != std::string_view::npos || uri.find("diagram") != std::string_view::npos) presentation_.notice("notice.documents.charts");
        else presentation_.notice("notice.documents.embedded_part");
    }

    void readTree(const XmlNode& group, std::vector<SlideShape>& out, const Transform& transform, std::size_t depth, bool decoration) {
        package_.checkDepth(depth);
        for (const auto& item : group.children) {
            if (item.kind != XmlNode::Kind::Element) continue;
            const auto name = item.localName();
            if (name == "AlternateContent") {
                const XmlNode* chosen = item.child("Fallback");
                if (!chosen) chosen = item.child("Choice");
                if (chosen) readTree(*chosen, out, transform, depth + 1, decoration);
                continue;
            }
            if (name != "sp" && name != "pic" && name != "graphicFrame" && name != "grpSp" && name != "cxnSp") continue;
            if (decoration && placeholderOf(item)) continue;
            if (!package_.countShape()) return;
            package_.checkStop();
            if (name == "grpSp") readGroup(item, out, transform, depth, decoration);
            else if (name == "pic") readPicture(item, out, transform);
            else if (name == "graphicFrame") readFrame(item, out, transform);
            else readShape(item, out, transform);
        }
    }

    void readGroup(const XmlNode& node, std::vector<SlideShape>& out, const Transform& transform, std::size_t depth, bool decoration) {
        const auto* xfrm = sub(node.child("grpSpPr"), "xfrm");
        const Box outer = box(xfrm);
        SlideShape container;
        container.kind = SlideShape::Kind::Group;
        describe(node, container);
        Transform inner = transform;
        if (outer.found) {
            place(container, outer, transform);
            const auto* childOffset = xfrm->child("chOff");
            const auto* childExtent = xfrm->child("chExt");
            const double childX = emu(childOffset, "x").value_or(outer.x), childY = emu(childOffset, "y").value_or(outer.y);
            const double childWidth = emu(childExtent, "cx").value_or(outer.width), childHeight = emu(childExtent, "cy").value_or(outer.height);
            const double scaleX = childWidth > 0 ? outer.width / childWidth : 1, scaleY = childHeight > 0 ? outer.height / childHeight : 1;
            inner.x = transform.x + (outer.x - childX * scaleX) * transform.scaleX;
            inner.y = transform.y + (outer.y - childY * scaleY) * transform.scaleY;
            inner.scaleX = scaleX * transform.scaleX;
            inner.scaleY = scaleY * transform.scaleY;
        }
        readTree(node, container.children, inner, depth + 1, decoration);
        if (!container.children.empty()) out.push_back(std::move(container));
    }

    std::optional<SlideFill> readBackground(const Part& source) {
        current_ = &source;
        const auto* background = sub(source.root.child("cSld"), "bg");
        if (!background) return {};
        if (const auto value = readFill(background->child("bgPr"))) return value;
        if (const auto* reference = background->child("bgRef")) {
            if (const auto value = readPaint(reference)) return SlideFill{SlideFill::Kind::Solid, value->color, value->alpha, 0};
        }
        return {};
    }

    void readNotes(const Part& slidePart, Slide& slide) {
        for (const auto& entry : slidePart.relations) {
            if (entry.second.external || !entry.second.type.ends_with("/notesSlide") || !package_.has(entry.second.target)) continue;
            const Part notes = loadPart(entry.second.target);
            current_ = &notes;
            const auto* tree = shapeTree(notes.root);
            if (!tree) return;
            for (const auto& item : tree->children) {
                const auto* ph = element(item, "sp") ? placeholderOf(item) : nullptr;
                if (!ph || attribute(ph, "type") != "body") continue;
                if (const auto* body = item.child("txBody")) {
                    TextStyle fallback = fallbackStyle(nullptr);
                    fallback.sizePt = 12;
                    for (auto& paragraph : readText(*body, defaults_, fallback)) slide.notes.push_back(std::move(paragraph));
                }
            }
            return;
        }
    }

    void readSlide(const std::string& path) {
        const Part slidePart = loadPart(path);
        layout_ = nullptr;
        for (const auto& entry : slidePart.relations) {
            if (!entry.second.external && entry.second.type.ends_with("/slideLayout") && package_.has(entry.second.target)) {
                layout_ = &getLayer(entry.second.target, false);
                break;
            }
        }
        master_ = layout_ ? layout_->parent : nullptr;
        theme_ = master_ ? &master_->theme : &fallbackTheme_;
        colorMap_ = master_ ? &master_->colorMap : nullptr;
        title_.clear();
        Slide slide;
        slide.hidden = attribute(&slidePart.root, "show") == "0";
        std::optional<SlideFill> background = readBackground(slidePart);
        if (!background && layout_) background = readBackground(layout_->part);
        if (!background && master_) background = readBackground(master_->part);
        slide.background = background.value_or(SlideFill{SlideFill::Kind::Solid, schemeColor("bg1"), 1, 0});
        const bool showMaster = attribute(&slidePart.root, "showMasterSp") != "0";
        slideLevel_ = false;
        if (master_ && showMaster && layout_->showMasterShapes) {
            current_ = &master_->part;
            if (const auto* tree = shapeTree(master_->part.root)) readTree(*tree, slide.shapes, {}, 0, true);
        }
        if (layout_ && showMaster) {
            current_ = &layout_->part;
            if (const auto* tree = shapeTree(layout_->part.root)) readTree(*tree, slide.shapes, {}, 0, true);
        }
        slideLevel_ = true;
        current_ = &slidePart;
        if (const auto* tree = shapeTree(slidePart.root)) readTree(*tree, slide.shapes, {}, 0, false);
        slideLevel_ = false;
        slide.title = title_;
        readNotes(slidePart, slide);
        current_ = nullptr;
        presentation_.slides.push_back(std::move(slide));
    }

    Package& package_;
    Presentation& presentation_;
    std::map<std::string, std::unique_ptr<Layer>, std::less<>> layers_;
    Levels defaults_;
    Theme fallbackTheme_;
    XmlNode tableStyles_;
    const Theme* theme_ = nullptr;
    const std::map<std::string, std::string, std::less<>>* colorMap_ = nullptr;
    Layer* master_ = nullptr;
    Layer* layout_ = nullptr;
    const Part* current_ = nullptr;
    bool slideLevel_ = false;
    std::string title_;
    std::uint32_t placeholderColor_ = 0;
};

}

void pptxPresentation(Package& package) {
    Reader(package).read();
}

}
