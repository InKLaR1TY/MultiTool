#include "slides_detail.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <set>

namespace mt::documents::slides {
namespace {

using Chain = std::vector<const XmlNode*>;
using Counters = std::array<int, 12>;

std::string_view qualified(const XmlNode* node, std::string_view space, std::string_view name) {
    if (!node) return {};
    const auto uri = std::string("urn:oasis:names:tc:opendocument:xmlns:") + std::string(space) + ":1.0";
    for (const auto& item : node->attributes) {
        if (item.localName() == name && (item.uri == uri || item.name == std::string(space == "drawing" ? "draw" : space) + ":" + std::string(name))) return item.value;
    }
    return {};
}

std::optional<double> percent(std::string_view text) {
    if (!text.ends_with('%')) return {};
    const auto value = number(text.substr(0, text.size() - 1));
    return value ? std::optional(*value / 100) : std::nullopt;
}

std::string geometryOf(std::string_view type) {
    if (type.starts_with("ooxml-")) return std::string(type.substr(6));
    static const std::map<std::string_view, std::string_view> names{{"rectangle", "rect"}, {"quadrat", "rect"}, {"round-rectangle", "roundRect"},
        {"round-quadrat", "roundRect"}, {"ellipse", "ellipse"}, {"circle", "ellipse"}, {"isosceles-triangle", "triangle"}, {"right-triangle", "rtTriangle"},
        {"diamond", "diamond"}, {"parallelogram", "parallelogram"}, {"trapezoid", "trapezoid"}, {"pentagon", "pentagon"}, {"hexagon", "hexagon"},
        {"octagon", "octagon"}, {"right-arrow", "rightArrow"}, {"left-arrow", "leftArrow"}, {"up-arrow", "upArrow"}, {"down-arrow", "downArrow"},
        {"chevron", "chevron"}, {"pentagon-right", "homePlate"}, {"star5", "star5"}};
    const auto found = names.find(type);
    return found == names.end() ? std::string{} : std::string(found->second);
}

SlideLine border(std::string_view text) {
    SlideLine result;
    std::size_t start = 0;
    bool none = false;
    while (start < text.size()) {
        auto end = text.find(' ', start);
        if (end == std::string_view::npos) end = text.size();
        const auto token = text.substr(start, end - start);
        if (const auto width = lengthPt(token)) result.widthPt = std::clamp(*width, 0.0, 100.0);
        else if (const auto color = hexColor(token)) result.color = *color;
        else if (token == "none" || token == "hidden") none = true;
        else if (token == "dashed" || token == "dotted") result.dashed = true;
        start = end + 1;
    }
    if (none) return {};
    if (result.widthPt <= 0 && text.find("solid") != std::string_view::npos) result.widthPt = 0.75;
    return result;
}

struct Context {
    Chain shape;
    std::string outline;
    TextStyle base;
    const XmlNode* listStyle = nullptr;
};

class Reader {
public:
    explicit Reader(Package& package) : package_(package), presentation_(package.presentation()) {}

    void read() {
        content_ = package_.xml("content.xml");
        if (package_.has("styles.xml")) styles_ = package_.xml("styles.xml");
        collect(styles_);
        collect(content_);
        const auto* deck = sub(content_.child("body"), "presentation");
        if (!deck) throw Failure{{"error.documents.not_slides", {}}};
        readMeta();
        bool sized = false;
        for (const auto& page : deck->children) {
            if (!element(page, "page")) continue;
            if (presentation_.slides.size() >= package_.options().maxSlides) {
                presentation_.notice("notice.documents.slides_limit");
                break;
            }
            package_.checkStop();
            const auto* master = find(masters_, qualified(&page, "drawing", "master-page-name"));
            if (!sized) {
                sized = true;
                readSize(master);
            }
            readPage(page, master);
        }
    }

private:
    static const XmlNode* find(const std::map<std::string, const XmlNode*, std::less<>>& list, std::string_view name) {
        const auto found = list.find(name);
        return found == list.end() ? nullptr : found->second;
    }

    void collect(const XmlNode& root) {
        for (const auto& group : root.children) {
            if (group.kind != XmlNode::Kind::Element) continue;
            const auto kind = group.localName();
            for (const auto& item : group.children) {
                if (item.kind != XmlNode::Kind::Element) continue;
                const auto name = item.localName();
                const auto own = std::string(attribute(&item, "name"));
                if (kind == "font-face-decls" && name == "font-face") {
                    auto face = std::string(attribute(&item, "font-family"));
                    std::erase_if(face, [](char letter) { return letter == '\'' || letter == '"'; });
                    fonts_[own] = face;
                } else if (kind == "master-styles" && name == "master-page") masters_[own] = &item;
                else if (name == "style") styleNodes_[std::string(attribute(&item, "family")) + "/" + own] = &item;
                else if (name == "default-style") styleNodes_[std::string(attribute(&item, "family")) + "/"] = &item;
                else if (name == "list-style") lists_[own] = &item;
                else if (name == "fill-image") images_[own] = &item;
                else if (name == "gradient") gradients_[own] = &item;
                else if (name == "page-layout") layouts_[own] = &item;
            }
        }
    }

    void readMeta() {
        if (!package_.has("meta.xml")) return;
        const auto meta = package_.xml("meta.xml");
        const auto* data = meta.child("meta");
        if (const auto* title = sub(data, "title")) presentation_.title = title->textContent();
        if (const auto* creator = sub(data, "creator")) presentation_.author = creator->textContent();
        else if (const auto* initial = sub(data, "initial-creator")) presentation_.author = initial->textContent();
        if (const auto* language = sub(data, "language")) presentation_.language = language->textContent();
    }

    void readSize(const XmlNode* master) {
        const XmlNode* layout = master ? find(layouts_, attribute(master, "page-layout-name")) : nullptr;
        if (!layout && !layouts_.empty()) layout = layouts_.begin()->second;
        const auto* properties = sub(layout, "page-layout-properties");
        presentation_.widthPt = std::clamp(lengthPt(attribute(properties, "page-width")).value_or(720), 36.0, 4000.0);
        presentation_.heightPt = std::clamp(lengthPt(attribute(properties, "page-height")).value_or(540), 36.0, 4000.0);
    }

    Chain chainOf(std::string_view kind, std::string_view name, bool withDefault) const {
        Chain result;
        std::string current(name);
        std::set<std::string> seen;
        while (!current.empty() && result.size() < 32 && seen.insert(current).second) {
            const auto* node = find(styleNodes_, std::string(kind) + "/" + current);
            if (!node) break;
            result.push_back(node);
            current = std::string(attribute(node, "parent-style-name"));
        }
        if (withDefault) {
            if (const auto* node = find(styleNodes_, std::string(kind) + "/")) result.push_back(node);
        }
        std::ranges::reverse(result);
        return result;
    }

    static std::string_view prop(const Chain& chain, std::string_view properties, std::string_view name) {
        for (auto item = chain.rbegin(); item != chain.rend(); ++item) {
            const auto value = attribute(sub(*item, properties), name);
            if (!value.empty()) return value;
        }
        return {};
    }

    void applyText(TextStyle& style, const XmlNode* properties) const {
        if (!properties) return;
        const auto size = attribute(properties, "font-size");
        if (const auto scale = percent(size)) style.sizePt = std::clamp(style.sizePt * *scale, 1.0, 4000.0);
        else if (const auto value = lengthPt(size)) style.sizePt = std::clamp(*value, 1.0, 4000.0);
        if (const auto weight = attribute(properties, "font-weight"); !weight.empty()) {
            style.bold = weight == "bold" || number(weight).value_or(400) >= 600;
        }
        if (const auto value = attribute(properties, "font-style"); !value.empty()) style.italic = value == "italic" || value == "oblique";
        if (const auto value = attribute(properties, "text-underline-style"); !value.empty()) style.underline = value != "none";
        if (const auto value = attribute(properties, "text-line-through-style"); !value.empty()) style.strike = value != "none";
        if (const auto value = hexColor(attribute(properties, "color"))) style.color = *value;
        if (const auto value = attribute(properties, "background-color"); !value.empty()) {
            if (const auto color = hexColor(value)) style.background = *color;
            else style.background.reset();
        }
        if (const auto value = attribute(properties, "font-variant"); !value.empty()) style.smallCaps = value == "small-caps";
        if (const auto value = attribute(properties, "text-position"); !value.empty()) {
            const auto amount = number(value.substr(0, value.find_first_of("% ")));
            style.script = value.starts_with("super") || amount.value_or(0) > 0 ? Script::Superscript
                : value.starts_with("sub") || amount.value_or(0) < 0 ? Script::Subscript : Script::None;
        }
        if (const auto face = attribute(properties, "font-name"); !face.empty()) {
            const auto found = fonts_.find(face);
            style.font = found == fonts_.end() ? std::string(face) : found->second;
        } else if (const auto family = attribute(properties, "font-family"); !family.empty()) {
            style.font = std::string(family);
            std::erase_if(style.font, [](char letter) { return letter == '\'' || letter == '"'; });
        }
    }

    void applyChainText(TextStyle& style, const Chain& chain) const {
        for (const auto* node : chain) applyText(style, sub(node, "text-properties"));
    }

    static void applyParagraph(SlideParagraph& paragraph, const Chain& chain) {
        for (const auto* node : chain) {
            const auto* properties = sub(node, "paragraph-properties");
            if (!properties) continue;
            const auto align = attribute(properties, "text-align");
            if (align == "start" || align == "left") paragraph.align = Align::Start;
            else if (align == "center") paragraph.align = Align::Center;
            else if (align == "end" || align == "right") paragraph.align = Align::End;
            else if (align == "justify") paragraph.align = Align::Justify;
            if (const auto value = lengthPt(attribute(properties, "margin-left"))) paragraph.marginPt = std::clamp(*value, 0.0, 4000.0);
            if (const auto value = lengthPt(attribute(properties, "text-indent"))) paragraph.indentPt = std::clamp(*value, -4000.0, 4000.0);
            if (const auto value = lengthPt(attribute(properties, "margin-top"))) paragraph.beforePt = std::clamp(*value, 0.0, 2000.0);
            if (const auto value = lengthPt(attribute(properties, "margin-bottom"))) paragraph.afterPt = std::clamp(*value, 0.0, 2000.0);
            if (const auto value = percent(attribute(properties, "line-height"))) paragraph.lineFactor = std::clamp(*value, 0.1, 10.0);
        }
    }

    std::optional<std::size_t> image(std::string_view address) {
        if (address.empty()) return {};
        if (address.find("://") != std::string_view::npos || address.starts_with('/') || address.starts_with("..")) {
            presentation_.notice("notice.documents.external_picture");
            return {};
        }
        return package_.picture(resolvePath("", address));
    }

    SlideFill fillOf(const Chain& chain, std::string_view properties, bool solidByDefault) {
        const auto kind = prop(chain, properties, "fill");
        const auto color = hexColor(prop(chain, properties, "fill-color"));
        const double alpha = std::clamp(percent(prop(chain, properties, "opacity")).value_or(1), 0.0, 1.0);
        if (kind == "none") return {};
        if (kind == "solid" || (kind.empty() && solidByDefault && color)) return {SlideFill::Kind::Solid, color.value_or(0xFFFFFFu), alpha, 0};
        if (kind == "gradient") {
            const auto* gradient = find(gradients_, prop(chain, properties, "fill-gradient-name"));
            const auto start = hexColor(attribute(gradient, "start-color")).value_or(color.value_or(0xFFFFFFu));
            const auto end = hexColor(attribute(gradient, "end-color")).value_or(start);
            return {SlideFill::Kind::Solid, mix(start, end, 0.5), alpha, 0};
        }
        if (kind == "bitmap") {
            const auto* picture = find(images_, prop(chain, properties, "fill-image-name"));
            if (const auto index = image(attribute(picture, "href"))) return {SlideFill::Kind::Picture, 0, alpha, *index};
            return {};
        }
        if (kind == "hatch" && color) return {SlideFill::Kind::Solid, *color, alpha, 0};
        return {};
    }

    static SlideLine lineOf(const Chain& chain, bool solidByDefault) {
        const auto kind = prop(chain, "graphic-properties", "stroke");
        const auto color = prop(chain, "graphic-properties", "stroke-color");
        if (kind == "none" || (kind.empty() && (!solidByDefault || color.empty()))) return {};
        SlideLine result;
        result.widthPt = std::clamp(lengthPt(prop(chain, "graphic-properties", "stroke-width")).value_or(0), 0.0, 500.0);
        if (result.widthPt < 0.75) result.widthPt = 0.75;
        result.color = hexColor(color).value_or(0u);
        result.alpha = std::clamp(percent(prop(chain, "graphic-properties", "stroke-opacity")).value_or(1), 0.0, 1.0);
        result.dashed = kind == "dash";
        return result;
    }

    static void boxProps(SlideShape& shape, const Chain& chain) {
        const auto vertical = prop(chain, "graphic-properties", "textarea-vertical-align");
        shape.vertical = vertical == "middle" ? Align::Center : vertical == "bottom" ? Align::End : Align::Start;
        if (const auto all = lengthPt(prop(chain, "graphic-properties", "padding"))) shape.insetPt.fill(std::clamp(*all, 0.0, 1000.0));
        const std::array<std::string_view, 4> names{"padding-top", "padding-right", "padding-bottom", "padding-left"};
        for (std::size_t at = 0; at < names.size(); ++at) {
            if (const auto value = lengthPt(prop(chain, "graphic-properties", names[at]))) shape.insetPt[at] = std::clamp(*value, 0.0, 1000.0);
        }
        shape.wrap = prop(chain, "graphic-properties", "wrap-option") != "no-wrap";
    }

    void position(const XmlNode& node, SlideShape& shape) const {
        shape.widthPt = std::clamp(lengthPt(attribute(&node, "width")).value_or(0), 0.0, 1e5);
        shape.heightPt = std::clamp(lengthPt(attribute(&node, "height")).value_or(0), 0.0, 1e5);
        shape.xPt = lengthPt(attribute(&node, "x")).value_or(0);
        shape.yPt = lengthPt(attribute(&node, "y")).value_or(0);
        auto text = attribute(&node, "transform");
        double angle = 0, moveX = 0, moveY = 0;
        bool moved = false;
        while (!text.empty()) {
            const auto open = text.find('(');
            const auto close = text.find(')', open == std::string_view::npos ? 0 : open);
            if (open == std::string_view::npos || close == std::string_view::npos) break;
            auto name = text.substr(0, open);
            while (!name.empty() && name.front() == ' ') name.remove_prefix(1);
            while (!name.empty() && name.back() == ' ') name.remove_suffix(1);
            auto arguments = text.substr(open + 1, close - open - 1);
            std::vector<std::string_view> tokens;
            while (!arguments.empty()) {
                const auto skip = arguments.find_first_not_of(" ,");
                if (skip == std::string_view::npos) break;
                arguments.remove_prefix(skip);
                const auto end = std::min(arguments.find_first_of(" ,"), arguments.size());
                tokens.push_back(arguments.substr(0, end));
                arguments.remove_prefix(end);
            }
            if (name == "rotate" && !tokens.empty()) angle += number(tokens[0]).value_or(0);
            else if (name == "translate" && !tokens.empty()) {
                moveX += lengthPt(tokens[0]).value_or(0);
                moveY += tokens.size() > 1 ? lengthPt(tokens[1]).value_or(0) : 0;
                moved = true;
            }
            text.remove_prefix(close + 1);
        }
        if (!moved && angle == 0) return;
        const double halfWidth = shape.widthPt / 2, halfHeight = shape.heightPt / 2;
        const double centerX = halfWidth * std::cos(angle) + halfHeight * std::sin(angle) + (moved ? moveX : shape.xPt);
        const double centerY = -halfWidth * std::sin(angle) + halfHeight * std::cos(angle) + (moved ? moveY : shape.yPt);
        shape.xPt = centerX - halfWidth;
        shape.yPt = centerY - halfHeight;
        shape.rotation = -angle * 180 / std::numbers::pi;
    }

    static const XmlNode* levelOf(const XmlNode* list, int level) {
        if (!list) return nullptr;
        const auto wanted = std::to_string(level);
        for (const auto& item : list->children) {
            if (item.kind == XmlNode::Kind::Element && attribute(&item, "level") == wanted) return &item;
        }
        return nullptr;
    }

    static std::string markerOf(const XmlNode& style, Counters& counters, int level, bool& numbered) {
        const auto at = static_cast<std::size_t>(level);
        for (std::size_t deeper = at + 1; deeper < counters.size(); ++deeper) counters[deeper] = 0;
        const auto kind = style.localName();
        if (kind == "list-level-style-bullet") {
            const auto sign = attribute(&style, "bullet-char");
            return sign.empty() ? utf8(0x2022) : std::string(sign);
        }
        if (kind != "list-level-style-number") return kind == "list-level-style-image" ? utf8(0x2022) : std::string{};
        const int start = static_cast<int>(std::clamp(number(attribute(&style, "start-value")).value_or(1), 1.0, 32767.0));
        counters[at] = counters[at] == 0 ? start : counters[at] + 1;
        const auto format = attribute(&style, "num-format");
        const auto prefix = std::string(attribute(&style, "num-prefix")), suffix = std::string(attribute(&style, "num-suffix"));
        if (format.empty()) return prefix + suffix;
        numbered = true;
        return prefix + numberText(counters[at], format) + suffix;
    }

    static void applyListLevel(SlideParagraph& paragraph, const XmlNode* style) {
        const auto* properties = sub(style, "list-level-properties");
        if (!properties) return;
        if (const auto* alignment = properties->child("list-level-label-alignment")) {
            if (const auto value = lengthPt(attribute(alignment, "margin-left"))) paragraph.marginPt = std::clamp(*value, 0.0, 4000.0);
            if (const auto value = lengthPt(attribute(alignment, "text-indent"))) paragraph.indentPt = std::clamp(*value, -4000.0, 4000.0);
        } else {
            const double before = lengthPt(attribute(properties, "space-before")).value_or(0);
            const double label = lengthPt(attribute(properties, "min-label-width")).value_or(0);
            if (before > 0 || label > 0) {
                paragraph.marginPt = std::clamp(before + label, 0.0, 4000.0);
                paragraph.indentPt = -std::clamp(label, 0.0, 4000.0);
            }
        }
        if (const auto color = hexColor(attribute(sub(style, "text-properties"), "color"))) paragraph.bulletColor = *color;
    }

    void addText(SlideParagraph& paragraph, std::string_view text, const TextStyle& style, const std::string& link, bool collapse) {
        std::string clean;
        for (const char letter : text) {
            const bool space = letter == ' ' || letter == '\n' || letter == '\r' || letter == '\t';
            if (collapse && space) {
                const bool atStart = clean.empty() && (paragraph.runs.empty() || paragraph.runs.back().text.empty() || paragraph.runs.back().text.back() == ' ');
                if (atStart || (!clean.empty() && clean.back() == ' ')) continue;
                clean += ' ';
            } else clean += letter;
        }
        if (clean.empty()) return;
        if (!paragraph.runs.empty() && !paragraph.runs.back().lineBreak && paragraph.runs.back().style == style && paragraph.runs.back().link == link) {
            paragraph.runs.back().text += clean;
            return;
        }
        if (!package_.countRun()) return;
        paragraph.runs.push_back({std::move(clean), style, link, false});
    }

    void inlines(const XmlNode& node, const TextStyle& style, const std::string& link, SlideParagraph& paragraph, std::size_t depth) {
        package_.checkDepth(depth);
        for (const auto& item : node.children) {
            if (item.kind == XmlNode::Kind::Text) {
                addText(paragraph, item.text, style, link, true);
                continue;
            }
            if (item.kind != XmlNode::Kind::Element) continue;
            const auto name = item.localName();
            if (name == "span") {
                TextStyle inner = style;
                applyChainText(inner, chainOf("text", attribute(&item, "style-name"), false));
                inlines(item, inner, link, paragraph, depth + 1);
            } else if (name == "a") {
                const auto address = std::string(attribute(&item, "href"));
                inlines(item, style, safeLink(address) ? address : link, paragraph, depth + 1);
            } else if (name == "s") {
                const auto count = static_cast<std::size_t>(std::clamp(number(attribute(&item, "c")).value_or(1), 1.0, 1000.0));
                addText(paragraph, std::string(count, ' '), style, link, false);
            } else if (name == "tab") addText(paragraph, "\t", style, link, false);
            else if (name == "line-break") {
                if (package_.countRun()) paragraph.runs.push_back({{}, style, link, true});
            } else if (name == "page-number") addText(paragraph, std::to_string(presentation_.slides.size() + 1), style, link, false);
            else if (name != "soft-page-break" && name != "annotation" && name != "bookmark" && name != "bookmark-start" && name != "bookmark-end") {
                inlines(item, style, link, paragraph, depth + 1);
            }
        }
    }

    SlideParagraph readParagraph(const XmlNode& node, const Context& context, int level, std::size_t depth) {
        SlideParagraph paragraph;
        paragraph.level = std::max(0, level - 1);
        Chain chain = context.shape;
        if (level > 1 && !context.outline.empty()) {
            const auto more = chainOf("presentation", context.outline + std::to_string(level), false);
            chain.insert(chain.end(), more.begin(), more.end());
        }
        const auto own = chainOf("paragraph", attribute(&node, "style-name"), false);
        chain.insert(chain.end(), own.begin(), own.end());
        TextStyle style = context.base;
        applyChainText(style, Chain(chain.begin() + static_cast<std::ptrdiff_t>(context.shape.size()), chain.end()));
        applyParagraph(paragraph, chain);
        paragraph.base = style;
        inlines(node, style, {}, paragraph, depth + 1);
        return paragraph;
    }

    void readList(const XmlNode& list, std::vector<SlideParagraph>& out, const Context& context, int level, const XmlNode* inherited, Counters& counters, std::size_t depth) {
        package_.checkDepth(depth);
        const XmlNode* own = inherited;
        if (const auto* named = find(lists_, attribute(&list, "style-name"))) own = named;
        if (!own) own = context.listStyle;
        const int inner = std::min(level + 1, 10);
        const XmlNode* style = levelOf(own, inner);
        for (const auto& entry : list.children) {
            const bool header = element(entry, "list-header");
            if (!element(entry, "list-item") && !header) continue;
            bool numbered = false;
            const auto marker = !header && style ? markerOf(*style, counters, inner, numbered) : std::string{};
            bool first = true;
            for (const auto& item : entry.children) {
                if (element(item, "p") || element(item, "h")) {
                    auto paragraph = readParagraph(item, context, inner, depth + 1);
                    applyListLevel(paragraph, style);
                    if (first && hasText({paragraph})) {
                        paragraph.bullet = marker;
                        paragraph.numbered = numbered;
                    }
                    first = false;
                    out.push_back(std::move(paragraph));
                } else if (element(item, "list")) readList(item, out, context, inner, own, counters, depth + 1);
            }
        }
    }

    void readBlocks(const XmlNode& holder, std::vector<SlideParagraph>& out, const Context& context) {
        Counters counters{};
        for (const auto& item : holder.children) {
            if (element(item, "p") || element(item, "h")) out.push_back(readParagraph(item, context, 1, 1));
            else if (element(item, "list")) readList(item, out, context, 0, nullptr, counters, 1);
        }
    }

    Context contextOf(const Chain& chain, std::string_view textStyle) const {
        Context context;
        context.shape = chain;
        context.base.sizePt = 18;
        context.base.font = "Liberation Sans";
        context.base.color = 0;
        applyChainText(context.base, chain);
        applyChainText(context.base, chainOf("paragraph", textStyle, false));
        for (const auto* node : chain) {
            const auto name = attribute(node, "name");
            if (name.ends_with("-outline1")) context.outline = std::string(name.substr(0, name.size() - 1));
            if (const auto* list = sub(sub(node, "graphic-properties"), "list-style")) context.listStyle = list;
        }
        return context;
    }

    Chain shapeChain(const XmlNode& node) const {
        if (const auto name = qualified(&node, "presentation", "style-name"); !name.empty()) return chainOf("presentation", name, true);
        auto result = chainOf("graphic", qualified(&node, "drawing", "style-name"), true);
        if (result.empty()) result = chainOf("graphic", {}, true);
        return result;
    }

    void readText(const XmlNode& holder, SlideShape& shape, const Chain& chain, const XmlNode& owner) {
        const auto context = contextOf(chain, qualified(&owner, "drawing", "text-style-name"));
        readBlocks(holder, shape.paragraphs, context);
    }

    void readTable(const XmlNode& table, SlideShape& shape) {
        shape.kind = SlideShape::Kind::Table;
        std::vector<const XmlNode*> rows;
        const auto gather = [&](const XmlNode& group, const auto& self) -> void {
            for (const auto& item : group.children) {
                if (element(item, "table-row")) rows.push_back(&item);
                else if (element(item, "table-header-rows") || element(item, "table-rows") || element(item, "table-row-group")) self(item, self);
                else if (element(item, "table-column") && shape.columnsPt.size() < 1000) {
                    const auto repeat = static_cast<std::size_t>(std::clamp(number(attribute(&item, "number-columns-repeated")).value_or(1), 1.0, 1000.0));
                    const auto width = lengthPt(prop(chainOf("table-column", attribute(&item, "style-name"), false), "table-column-properties", "column-width"));
                    for (std::size_t at = 0; at < repeat && shape.columnsPt.size() < 1000; ++at) shape.columnsPt.push_back(std::clamp(width.value_or(0), 0.0, 1e5));
                }
            }
        };
        gather(table, gather);
        const double share = shape.columnsPt.empty() ? 0 : shape.widthPt / static_cast<double>(shape.columnsPt.size());
        for (auto& width : shape.columnsPt) {
            if (width <= 0) width = share;
        }
        for (const auto* rowNode : rows) {
            SlideRow row;
            const auto rowStyle = chainOf("table-row", attribute(rowNode, "style-name"), false);
            auto height = lengthPt(prop(rowStyle, "table-row-properties", "row-height"));
            if (!height) height = lengthPt(prop(rowStyle, "table-row-properties", "min-row-height"));
            row.heightPt = std::clamp(height.value_or(0), 0.0, 1e5);
            for (const auto& cellNode : rowNode->children) {
                if (!element(cellNode, "table-cell")) continue;
                if (!package_.countShape()) break;
                SlideCell cell;
                cell.columns = static_cast<int>(std::clamp(number(attribute(&cellNode, "number-columns-spanned")).value_or(1), 1.0, 1000.0));
                cell.rows = static_cast<int>(std::clamp(number(attribute(&cellNode, "number-rows-spanned")).value_or(1), 1.0, 1000.0));
                const auto cellStyle = chainOf("table-cell", attribute(&cellNode, "style-name"), false);
                cell.fill = fillOf(cellStyle, "graphic-properties", true);
                if (cell.fill.kind == SlideFill::Kind::None) {
                    if (const auto color = hexColor(prop(cellStyle, "table-cell-properties", "background-color"))) cell.fill = {SlideFill::Kind::Solid, *color, 1, 0};
                }
                const std::array<std::string_view, 4> sides{"border-top", "border-right", "border-bottom", "border-left"};
                for (std::size_t at = 0; at < sides.size(); ++at) {
                    for (const auto properties : {"paragraph-properties", "table-cell-properties", "graphic-properties"}) {
                        auto value = prop(cellStyle, properties, sides[at]);
                        if (value.empty()) value = prop(cellStyle, properties, "border");
                        if (!value.empty()) {
                            cell.edges[at] = border(value);
                            break;
                        }
                    }
                }
                const auto vertical = prop(cellStyle, "graphic-properties", "textarea-vertical-align");
                cell.vertical = vertical == "middle" ? Align::Center : vertical == "bottom" ? Align::End : Align::Start;
                auto context = contextOf(cellStyle, {});
                readBlocks(cellNode, cell.paragraphs, context);
                row.cells.push_back(std::move(cell));
            }
            shape.rows.push_back(std::move(row));
        }
    }

    void readFrame(const XmlNode& node, SlideShape& shape, const Chain& chain) {
        for (const auto& item : node.children) {
            if (item.kind != XmlNode::Kind::Element) continue;
            const auto name = item.localName();
            if (name == "text-box") {
                readText(item, shape, chain, node);
                return;
            }
            if (name == "table") {
                readTable(item, shape);
                return;
            }
            if (name == "object" || name == "object-ole" || name == "plugin") {
                presentation_.notice(name == "object" ? "notice.documents.charts" : "notice.documents.embedded_part");
                if (name == "plugin") presentation_.notice("notice.documents.media");
                return;
            }
        }
        for (const auto& item : node.children) {
            if (!element(item, "image")) continue;
            if (const auto index = image(attribute(&item, "href"))) {
                shape.kind = SlideShape::Kind::Picture;
                shape.picture = *index;
                return;
            }
        }
    }

    void readShapes(const XmlNode& container, std::vector<SlideShape>& out, std::size_t depth, bool master) {
        package_.checkDepth(depth);
        for (const auto& item : container.children) {
            if (item.kind != XmlNode::Kind::Element) continue;
            const auto name = item.localName();
            static const std::set<std::string_view, std::less<>> known{"frame", "rect", "ellipse", "circle", "custom-shape", "line", "connector", "g",
                "polygon", "polyline", "path", "caption", "measure"};
            if (!known.contains(name)) continue;
            const auto kind = qualified(&item, "presentation", "class");
            if (master && !kind.empty()) continue;
            if (qualified(&item, "presentation", "placeholder") == "true") continue;
            if (!package_.countShape()) return;
            package_.checkStop();
            SlideShape shape;
            shape.name = std::string(attribute(&item, "name"));
            if (const auto* description = item.child("desc")) shape.description = description->textContent();
            if (name == "g") {
                shape.kind = SlideShape::Kind::Group;
                readShapes(item, shape.children, depth + 1, master);
                if (!shape.children.empty()) out.push_back(std::move(shape));
                continue;
            }
            const auto chain = shapeChain(item);
            const bool frame = name == "frame";
            if (!kind.empty()) shape.placeholder = std::string(kind);
            if (name == "line" || name == "connector") {
                const double x1 = lengthPt(attribute(&item, "x1")).value_or(0), y1 = lengthPt(attribute(&item, "y1")).value_or(0);
                const double x2 = lengthPt(attribute(&item, "x2")).value_or(0), y2 = lengthPt(attribute(&item, "y2")).value_or(0);
                shape.xPt = std::min(x1, x2);
                shape.yPt = std::min(y1, y2);
                shape.widthPt = std::abs(x2 - x1);
                shape.heightPt = std::abs(y2 - y1);
                shape.flipH = x2 < x1;
                shape.flipV = y2 < y1;
                shape.geometry = "line";
                shape.line = lineOf(chain, true);
                if (shape.line.widthPt <= 0) shape.line = {0.75, 0, 1, false};
            } else {
                position(item, shape);
                shape.fill = fillOf(chain, "graphic-properties", !frame);
                shape.line = lineOf(chain, !frame);
                if (name == "ellipse" || name == "circle") shape.geometry = "ellipse";
                else if (name == "rect" && lengthPt(attribute(&item, "corner-radius")).value_or(0) > 0) shape.geometry = "roundRect";
                else if (name == "custom-shape") {
                    shape.geometry = geometryOf(attribute(item.child("enhanced-geometry"), "type"));
                    if (shape.geometry.empty()) {
                        shape.geometry = "rect";
                        presentation_.notice("notice.documents.shapes");
                    }
                } else if (name != "rect" && name != "frame" && name != "caption") presentation_.notice("notice.documents.shapes");
            }
            boxProps(shape, chain);
            if (frame) readFrame(item, shape, chain);
            else readText(item, shape, chain, item);
            if (kind == "title" && title_.empty()) title_ = plain(shape.paragraphs);
            const bool visible = shape.kind != SlideShape::Kind::Shape || shape.fill.kind != SlideFill::Kind::None || shape.line.widthPt > 0 || hasText(shape.paragraphs);
            if (visible) out.push_back(std::move(shape));
        }
    }

    void readPage(const XmlNode& page, const XmlNode* master) {
        Slide slide;
        title_.clear();
        auto pageStyle = chainOf("drawing-page", qualified(&page, "drawing", "style-name"), false);
        slide.hidden = prop(pageStyle, "drawing-page-properties", "visibility") == "hidden" || qualified(&page, "presentation", "visibility") == "hidden";
        SlideFill background = fillOf(pageStyle, "drawing-page-properties", true);
        if (background.kind == SlideFill::Kind::None && prop(pageStyle, "drawing-page-properties", "fill") != "none" && master) {
            background = fillOf(chainOf("drawing-page", qualified(master, "drawing", "style-name"), false), "drawing-page-properties", true);
        }
        slide.background = background.kind == SlideFill::Kind::None ? SlideFill{SlideFill::Kind::Solid, 0xFFFFFF, 1, 0} : background;
        if (master) readShapes(*master, slide.shapes, 0, true);
        readShapes(page, slide.shapes, 0, false);
        slide.title = title_;
        if (const auto* notes = page.child("notes")) {
            for (const auto& item : notes->children) {
                if (!element(item, "frame") || qualified(&item, "presentation", "class") != "notes") continue;
                if (const auto* box = item.child("text-box")) {
                    auto context = contextOf(shapeChain(item), {});
                    context.base.sizePt = 12;
                    readBlocks(*box, slide.notes, context);
                }
            }
        }
        presentation_.slides.push_back(std::move(slide));
    }

    Package& package_;
    Presentation& presentation_;
    XmlNode content_, styles_;
    std::map<std::string, const XmlNode*, std::less<>> styleNodes_, lists_, images_, gradients_, layouts_, masters_;
    std::map<std::string, std::string, std::less<>> fonts_;
    std::string title_;
};

}

void odpPresentation(Package& package) {
    Reader(package).read();
}

}
