#include "odt_rtf_common.h"

#include "docx_write_detail.h"

#include "formats/xml.h"
#include "formats/zip.h"

#include <map>
#include <set>

namespace mt::documents {
namespace {

using namespace office_formats;
using formats::XmlWriter;

constexpr std::string_view writeKey = "error.documents.write_odt";
constexpr std::string_view textMime = "application/vnd.oasis.opendocument.text";
constexpr std::string_view formulaMime = "application/vnd.oasis.opendocument.formula";
constexpr std::string_view rootNamespaces =
    " xmlns:office=\"urn:oasis:names:tc:opendocument:xmlns:office:1.0\""
    " xmlns:style=\"urn:oasis:names:tc:opendocument:xmlns:style:1.0\""
    " xmlns:text=\"urn:oasis:names:tc:opendocument:xmlns:text:1.0\""
    " xmlns:table=\"urn:oasis:names:tc:opendocument:xmlns:table:1.0\""
    " xmlns:draw=\"urn:oasis:names:tc:opendocument:xmlns:drawing:1.0\""
    " xmlns:fo=\"urn:oasis:names:tc:opendocument:xmlns:xsl-fo-compatible:1.0\""
    " xmlns:xlink=\"http://www.w3.org/1999/xlink\""
    " xmlns:dc=\"http://purl.org/dc/elements/1.1/\""
    " xmlns:meta=\"urn:oasis:names:tc:opendocument:xmlns:meta:1.0\""
    " xmlns:svg=\"urn:oasis:names:tc:opendocument:xmlns:svg-compatible:1.0\""
    " xmlns:math=\"http://www.w3.org/1998/Math/MathML\""
    " office:version=\"1.3\"";

std::string number(double value) {
    auto text = std::format("{:.3f}", bounded(value));
    while (text.back() == '0') text.pop_back();
    if (text.back() == '.') text.pop_back();
    if (text == "-0") text = "0";
    return text;
}

std::string pt(double value) { return number(value) + "pt"; }

std::string hex(std::uint32_t value) { return std::format("#{:06x}", value & 0xFFFFFF); }

std::string edge(const Edge& value) {
    return value.widthPt > 0 ? pt(std::clamp(value.widthPt, 0.05, 12.0)) + " solid " + hex(value.color) : "none";
}

std::string family(std::string_view font) {
    std::string result = "'";
    for (const char letter : font.substr(0, 128)) {
        if (letter != '\'' && letter != '"' && static_cast<unsigned char>(letter) >= 0x20) result += letter;
    }
    return result + "'";
}

std::string textXml(std::string_view root, const std::function<void(XmlWriter&)>& body) {
    formats::MemorySink sink(maxContent);
    XmlWriter xml(sink, {.declaration = false});
    xml.start(root);
    body(xml);
    xml.end();
    require(xml.finish(), writeKey);
    return std::string(formats::asText(sink.bytes()));
}

using Values = std::vector<std::pair<std::string, std::string>>;

struct Properties {
    std::string element;
    Values values;
};

struct Definition {
    std::string family, parent, name;
    std::vector<Properties> groups;
};

struct ListLevelDefinition {
    bool ordered = false;
    int start = 1, levels = 1;
    std::string format = "1", prefix, suffix = ".", bullet = "\xe2\x80\xa2";
};

class StyleSet {
public:
    explicit StyleSet(std::string prefix) : prefix_(std::move(prefix)) {}

    std::string add(Definition definition, std::string_view letter) {
        std::erase_if(definition.groups, [](const Properties& group) { return group.values.empty(); });
        if (definition.groups.empty()) return definition.parent;
        std::string key = definition.family + '\n' + definition.parent;
        for (const auto& group : definition.groups) {
            key += '\n' + group.element;
            for (const auto& [name, value] : group.values) key += '\n' + name + '=' + value;
        }
        if (const auto found = names_.find(key); found != names_.end()) return found->second;
        limit(definitions_.size() >= maxNodes);
        definition.name = prefix_ + std::string(letter) + std::to_string(definitions_.size() + 1);
        names_.emplace(std::move(key), definition.name);
        definitions_.push_back(std::move(definition));
        return definitions_.back().name;
    }

    std::string text(const TextStyle& style) {
        Values values;
        textValues(style, values);
        return add({"text", {}, {}, {{"style:text-properties", std::move(values)}}}, "T");
    }

    static void textValues(const TextStyle& style, Values& values) {
        if (!style.font.empty()) values.emplace_back("style:font-name", family(style.font));
        else if (style.code) values.emplace_back("fo:font-family", "'Courier New'");
        if (style.sizePt > 0) values.emplace_back("fo:font-size", pt(std::clamp(style.sizePt, 1.0, 1000.0)));
        if (style.bold) {
            values.emplace_back("fo:font-weight", "bold");
            values.emplace_back("style:font-weight-complex", "bold");
        }
        if (style.italic) {
            values.emplace_back("fo:font-style", "italic");
            values.emplace_back("style:font-style-complex", "italic");
        }
        if (style.smallCaps) values.emplace_back("fo:font-variant", "small-caps");
        if (style.underline) {
            values.emplace_back("style:text-underline-style", "solid");
            values.emplace_back("style:text-underline-width", "auto");
            values.emplace_back("style:text-underline-color", "font-color");
        }
        if (style.strike) values.emplace_back("style:text-line-through-style", "solid");
        if (style.script != Script::None) values.emplace_back("style:text-position", style.script == Script::Superscript ? "super 58%" : "sub 58%");
        if (style.color) values.emplace_back("fo:color", hex(*style.color));
        if (style.background) values.emplace_back("fo:background-color", hex(*style.background));
        for (auto& [name, value] : values) {
            if (name == "style:font-name") name = "fo:font-family";
        }
    }

    std::string list(std::vector<ListLevelDefinition> levels) {
        limit(lists_.size() >= maxNodes);
        lists_.push_back({prefix_ + "L" + std::to_string(lists_.size() + 1), std::move(levels)});
        return lists_.back().name;
    }

    void write(XmlWriter& xml, std::stop_token token) const {
        for (const auto& definition : definitions_) {
            stop(token);
            xml.start("style:style").attribute("style:name", definition.name).attribute("style:family", definition.family);
            if (!definition.parent.empty()) xml.attribute("style:parent-style-name", definition.parent);
            for (const auto& group : definition.groups) {
                xml.start(group.element);
                for (const auto& [name, value] : group.values) xml.attribute(name, value);
                xml.end();
            }
            xml.end();
        }
        for (const auto& listDefinition : lists_) {
            stop(token);
            xml.start("text:list-style").attribute("style:name", listDefinition.name);
            for (std::size_t at = 0; at < listDefinition.levels.size(); ++at) {
                const auto& level = listDefinition.levels[at];
                const auto indent = 0.25 * static_cast<double>(at + 1);
                if (level.ordered) {
                    xml.start("text:list-level-style-number").attribute("text:level", std::to_string(at + 1));
                    if (!level.prefix.empty()) xml.attribute("style:num-prefix", level.prefix);
                    if (!level.suffix.empty()) xml.attribute("style:num-suffix", level.suffix);
                    xml.attribute("style:num-format", level.format);
                    if (level.start != 1) xml.attribute("text:start-value", std::to_string(level.start));
                    if (level.levels > 1) xml.attribute("text:display-levels", std::to_string(level.levels));
                } else {
                    xml.start("text:list-level-style-bullet").attribute("text:level", std::to_string(at + 1)).attribute("text:bullet-char", level.bullet);
                }
                xml.start("style:list-level-properties").attribute("text:list-level-position-and-space-mode", "label-alignment");
                xml.start("style:list-level-label-alignment").attribute("text:label-followed-by", "listtab")
                    .attribute("text:list-tab-stop-position", number(indent) + "in").attribute("fo:text-indent", "-0.25in")
                    .attribute("fo:margin-left", number(indent) + "in").end();
                xml.end().end();
            }
            xml.end();
        }
    }

private:
    struct ListDefinition {
        std::string name;
        std::vector<ListLevelDefinition> levels;
    };

    std::string prefix_;
    std::map<std::string, std::string> names_;
    std::vector<Definition> definitions_;
    std::vector<ListDefinition> lists_;
};

struct Media {
    std::string file;
    double width = 0, height = 0;
    bool ready = false;
};

struct Package {
    std::string name, type;
    formats::Bytes bytes;
};

ListLevelDefinition levelOf(const ListItem& item, std::size_t level) {
    ListLevelDefinition result;
    result.ordered = item.ordered;
    result.start = item.number;
    if (!item.ordered) {
        if (!item.marker.empty() && item.marker.size() <= 8 && item.marker.find_first_of("0123456789") == std::string::npos) result.bullet = item.marker;
        return result;
    }
    const auto& marker = item.marker;
    if (marker.empty() || marker.size() > 64) return result;
    const auto first = marker.find_first_of("0123456789");
    if (first != std::string::npos) {
        const auto last = marker.find_last_of("0123456789");
        int runs = 0;
        for (std::size_t at = first; at <= last; ++at) {
            if (formats::detail::isDigit(marker[at]) && (at == first || !formats::detail::isDigit(marker[at - 1]))) ++runs;
        }
        result.prefix = marker.substr(0, first);
        result.suffix = marker.substr(last + 1);
        result.levels = std::clamp(runs, 1, static_cast<int>(level) + 1);
        return result;
    }
    for (const auto* format : {"a", "A", "i", "I"}) {
        const auto letters = counter(item.number, format);
        if (const auto at = marker.find(letters); at != std::string::npos) {
            result.format = format;
            result.prefix = marker.substr(0, at);
            result.suffix = marker.substr(at + letters.size());
            return result;
        }
    }
    return result;
}

class OdtWriter {
public:
    OdtWriter(const Document& document, Converted& result, std::stop_token token) : document_(document), result_(result), stop_(token) {}

    void write(formats::ZipWriter& zip) {
        formats::ZipAddOptions stored;
        stored.method = formats::ZipMethod::Stored;
        stored.stop = stop_;
        require(zip.add("mimetype", formats::asBytes(textMime), stored), writeKey);

        StyleSet body("");
        firstPage_ = document_.page.firstNumber;
        const auto bodyXml = textXml("office:body", [&](XmlWriter& xml) {
            xml.start("office:text");
            blocks(xml, body, document_.blocks, 0);
            if (document_.blocks.empty()) xml.start("text:p").attribute("text:style-name", "Standard").end();
            xml.end();
        });
        const auto automatic = textXml("office:automatic-styles", [&](XmlWriter& xml) { body.write(xml, stop_); });
        add(zip, "content.xml", std::string("<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<office:document-content") +
            std::string(rootNamespaces) + ">" + automatic + bodyXml + "</office:document-content>");

        StyleSet master("M");
        firstPage_.reset();
        const auto masterXml = textXml("office:master-styles", [&](XmlWriter& xml) { masterPage(xml, master); });
        const auto masterAutomatic = textXml("office:automatic-styles", [&](XmlWriter& xml) {
            pageLayout(xml);
            master.write(xml, stop_);
        });
        add(zip, "styles.xml", std::string("<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<office:document-styles") +
            std::string(rootNamespaces) + ">" + textXml("office:styles", [&](XmlWriter& xml) { commonStyles(xml); }) +
            masterAutomatic + masterXml + "</office:document-styles>");

        add(zip, "meta.xml", std::string("<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<office:document-meta") + std::string(rootNamespaces) + ">" +
            textXml("office:meta", [&](XmlWriter& xml) {
                xml.element("meta:generator", "MultiTool");
                if (!document_.title.empty()) xml.element("dc:title", document_.title);
                if (!document_.author.empty()) {
                    xml.element("meta:initial-creator", document_.author);
                    xml.element("dc:creator", document_.author);
                }
                if (!document_.language.empty()) xml.element("dc:language", document_.language);
            }) + "</office:document-meta>");

        for (const auto& file : files_) {
            stop(stop_);
            formats::ZipAddOptions options;
            options.stop = stop_;
            if (file.type.starts_with("image/png") || file.type.starts_with("image/jpeg") || file.type.starts_with("image/gif")) options.method = formats::ZipMethod::Stored;
            require(zip.add(file.name, file.bytes, options), writeKey);
        }
        add(zip, "META-INF/manifest.xml", manifest());
    }

private:
    void add(formats::ZipWriter& zip, std::string_view name, std::string_view text) {
        formats::ZipAddOptions options;
        options.stop = stop_;
        require(zip.add(name, formats::asBytes(text), options), writeKey);
    }

    std::string manifest() const {
        formats::MemorySink sink(maxContent);
        XmlWriter xml(sink);
        xml.start("manifest:manifest").attribute("xmlns:manifest", "urn:oasis:names:tc:opendocument:xmlns:manifest:1.0").attribute("manifest:version", "1.3");
        const auto entry = [&](std::string_view path, std::string_view type, bool version = false) {
            xml.start("manifest:file-entry").attribute("manifest:full-path", path);
            if (version) xml.attribute("manifest:version", "1.3");
            xml.attribute("manifest:media-type", type).end();
        };
        entry("/", textMime, true);
        entry("content.xml", "text/xml");
        entry("styles.xml", "text/xml");
        entry("meta.xml", "text/xml");
        for (const auto& object : objects_) entry(object + "/", formulaMime, true);
        for (const auto& file : files_) entry(file.name, file.type);
        xml.end();
        require(xml.finish(), writeKey);
        return std::string(formats::asText(sink.bytes()));
    }

    void commonStyles(XmlWriter& xml) const {
        xml.start("style:default-style").attribute("style:family", "paragraph");
        xml.start("style:paragraph-properties").attribute("style:writing-mode", "page").end();
        Values values;
        auto base = document_.text;
        if (base.sizePt <= 0) base.sizePt = 12;
        if (base.font.empty()) base.font = "Times New Roman";
        StyleSet::textValues(base, values);
        xml.start("style:text-properties");
        for (const auto& [name, value] : values) xml.attribute(name, value);
        const auto& language = document_.language;
        if (!language.empty() && language.size() < 32) {
            const auto dash = language.find('-');
            xml.attribute("fo:language", language.substr(0, dash));
            if (dash != std::string::npos) xml.attribute("fo:country", language.substr(dash + 1));
        }
        if (document_.hyphenation) xml.attribute("fo:hyphenate", "true");
        xml.end().end();
        const auto style = [&](std::string_view name, std::string_view display, std::string_view kind, std::string_view parent,
            const Values& paragraphValues, const Values& textValues, int outline = 0) {
            xml.start("style:style").attribute("style:name", name).attribute("style:display-name", display).attribute("style:family", kind);
            if (!parent.empty()) xml.attribute("style:parent-style-name", parent);
            if (outline > 0) xml.attribute("style:default-outline-level", std::to_string(outline));
            if (!paragraphValues.empty()) {
                xml.start("style:paragraph-properties");
                for (const auto& [key, value] : paragraphValues) xml.attribute(key, value);
                xml.end();
            }
            if (!textValues.empty()) {
                xml.start("style:text-properties");
                for (const auto& [key, value] : textValues) xml.attribute(key, value);
                xml.end();
            }
            xml.end();
        };
        style("Standard", "Standard", "paragraph", {}, {}, {});
        style("Heading", "Heading", "paragraph", "Standard", {{"fo:margin-top", "12pt"}, {"fo:margin-bottom", "6pt"}, {"fo:keep-with-next", "always"}}, {});
        constexpr std::array<std::string_view, 6> sizes{"20pt", "16pt", "14pt", "13pt", "12pt", "12pt"};
        for (int level = 1; level <= 6; ++level) {
            style(std::format("Heading_20_{}", level), std::format("Heading {}", level), "paragraph", "Heading", {},
                {{"fo:font-size", std::string(sizes[static_cast<std::size_t>(level - 1)])}, {"fo:font-weight", "bold"}, {"style:font-weight-complex", "bold"}}, level);
        }
        style("Preformatted_20_Text", "Preformatted Text", "paragraph", "Standard", {{"fo:margin-top", "0pt"}, {"fo:margin-bottom", "0pt"}},
            {{"fo:font-family", "'Courier New'"}, {"fo:font-size", "10pt"}});
        style("Quotations", "Quotations", "paragraph", "Standard", {{"fo:margin-left", "36pt"}, {"fo:margin-right", "36pt"}}, {});
        style("Table_20_Contents", "Table Contents", "paragraph", "Standard", {}, {});
        style("Footnote", "Footnote", "paragraph", "Standard", {{"fo:margin-left", "14pt"}, {"fo:text-indent", "-14pt"}}, {{"fo:font-size", "10pt"}});
        style("Header", "Header", "paragraph", "Standard", {}, {});
        style("Footer", "Footer", "paragraph", "Standard", {}, {});
        style("Horizontal_20_Line", "Horizontal Line", "paragraph", "Standard",
            {{"fo:margin-bottom", "6pt"}, {"fo:border-bottom", "0.75pt solid #808080"}, {"fo:padding", "0pt"}}, {{"fo:font-size", "6pt"}});
        style("Internet_20_link", "Internet link", "text", {}, {}, {{"fo:color", "#000080"}, {"style:text-underline-style", "solid"},
            {"style:text-underline-width", "auto"}, {"style:text-underline-color", "font-color"}});
    }

    void pageLayout(XmlWriter& xml) const {
        const auto& page = document_.page;
        xml.start("style:page-layout").attribute("style:name", "pm1");
        xml.start("style:page-layout-properties").attribute("fo:page-width", pt(std::clamp(page.widthPt, 36.0, 20000.0)))
            .attribute("fo:page-height", pt(std::clamp(page.heightPt, 36.0, 20000.0)))
            .attribute("style:print-orientation", page.widthPt > page.heightPt ? "landscape" : "portrait")
            .attribute("fo:margin-top", pt(std::clamp(page.topPt, 0.0, 5000.0))).attribute("fo:margin-bottom", pt(std::clamp(page.bottomPt, 0.0, 5000.0)))
            .attribute("fo:margin-left", pt(std::clamp(page.leftPt, 0.0, 5000.0))).attribute("fo:margin-right", pt(std::clamp(page.rightPt, 0.0, 5000.0)));
        if (page.firstNumber) xml.attribute("style:first-page-number", std::to_string(*page.firstNumber));
        xml.end();
        xml.start("style:header-style").start("style:header-footer-properties").attribute("fo:min-height", "0pt").attribute("fo:margin-bottom", "6pt").end().end();
        xml.start("style:footer-style").start("style:header-footer-properties").attribute("fo:min-height", "0pt").attribute("fo:margin-top", "6pt").end().end();
        xml.end();
    }

    void masterPage(XmlWriter& xml, StyleSet& styles) {
        xml.start("style:master-page").attribute("style:name", "Standard").attribute("style:page-layout-name", "pm1");
        const auto part = [&](std::string_view name, const std::vector<Block>& values) {
            if (values.empty()) return;
            xml.start(name);
            blocks(xml, styles, values, 1);
            xml.end();
        };
        part("style:header", document_.header);
        if (document_.page.ownFirst) {
            xml.start("style:header-first");
            if (document_.firstHeader.empty()) xml.start("text:p").attribute("text:style-name", "Header").end();
            else blocks(xml, styles, document_.firstHeader, 1);
            xml.end();
        }
        part("style:footer", document_.footer);
        if (document_.page.ownFirst) {
            xml.start("style:footer-first");
            if (document_.firstFooter.empty()) xml.start("text:p").attribute("text:style-name", "Footer").end();
            else blocks(xml, styles, document_.firstFooter, 1);
            xml.end();
        }
        xml.end();
    }

    void count() { limit(++nodes_ > maxNodes); }

    void blocks(XmlWriter& xml, StyleSet& styles, const std::vector<Block>& values, std::size_t depth) {
        limit(depth > maxDepth);
        for (std::size_t at = 0; at < values.size();) {
            stop(stop_);
            count();
            const auto& block = values[at];
            if (block.item && block.kind != Block::Kind::Table) {
                auto end = at + 1;
                while (end < values.size() && values[end].item && values[end].kind != Block::Kind::Table && values[end].item->list == block.item->list) ++end;
                list(xml, styles, values, at, end, depth);
                at = end;
                continue;
            }
            if (block.kind == Block::Kind::Table) table(xml, styles, block, depth);
            else paragraph(xml, styles, block, depth);
            ++at;
        }
    }

    void list(XmlWriter& xml, StyleSet& styles, const std::vector<Block>& values, std::size_t begin, std::size_t end, std::size_t depth) {
        const auto id = values[begin].item->list;
        auto known = lists_.find(id);
        if (known == lists_.end()) {
            std::vector<ListLevelDefinition> levels(10);
            std::array<bool, 10> seen{};
            for (auto at = begin; at < end; ++at) {
                const auto& item = *values[at].item;
                const auto level = static_cast<std::size_t>(std::clamp(item.level, 0, 9));
                if (!seen[level]) levels[level] = levelOf(item, level);
                seen[level] = true;
            }
            for (std::size_t level = 0; level < levels.size(); ++level) {
                if (!seen[level]) levels[level].ordered = level > 0 ? levels[level - 1].ordered : false;
            }
            known = lists_.emplace(id, ListRecord{styles.list(std::move(levels)), {}, false}).first;
        }
        auto& record = known->second;
        xml.start("text:list").attribute("text:style-name", record.style);
        if (record.used) xml.attribute("text:continue-numbering", "true");
        record.used = true;
        std::size_t open = 1;
        std::array<bool, 11> item{};
        const auto closeItem = [&] {
            if (item[open - 1]) {
                xml.end();
                item[open - 1] = false;
            }
        };
        for (auto at = begin; at < end; ++at) {
            stop(stop_);
            const auto& own = *values[at].item;
            const auto level = static_cast<std::size_t>(std::clamp(own.level, 0, 9));
            while (open > level + 1) {
                closeItem();
                xml.end();
                --open;
            }
            while (open < level + 1) {
                if (!item[open - 1]) {
                    xml.start("text:list-item");
                    item[open - 1] = true;
                }
                xml.start("text:list");
                ++open;
                item[open - 1] = false;
            }
            closeItem();
            xml.start("text:list-item");
            item[open - 1] = true;
            auto& expected = record.numbers[level];
            if (own.ordered && expected && *expected != own.number) xml.attribute("text:start-value", std::to_string(own.number));
            expected = own.number + 1;
            for (auto deeper = level + 1; deeper < record.numbers.size(); ++deeper) record.numbers[deeper].reset();
            paragraph(xml, styles, values[at], depth + 1);
        }
        while (open > 0) {
            closeItem();
            xml.end();
            --open;
        }
    }

    std::string paragraphStyle(StyleSet& styles, const Block& block, bool breakBefore, std::string_view parent) {
        Values paragraph;
        if (block.align != Align::Start) paragraph.emplace_back("fo:text-align", block.align == Align::Center ? "center" : block.align == Align::End ? "end" : "justify");
        const double left = (block.item ? 0 : block.leftPt) + 36.0 * std::clamp(block.quote, 0, 20);
        if (left != 0) paragraph.emplace_back("fo:margin-left", pt(left));
        if (block.rightPt != 0) paragraph.emplace_back("fo:margin-right", pt(block.rightPt));
        if (block.firstPt != 0 && !block.item) paragraph.emplace_back("fo:text-indent", pt(block.firstPt));
        if (block.beforePt > 0) paragraph.emplace_back("fo:margin-top", pt(block.beforePt));
        if (block.afterPt > 0) paragraph.emplace_back("fo:margin-bottom", pt(block.afterPt));
        if (block.lineFactor > 0) paragraph.emplace_back("fo:line-height", number(std::clamp(block.lineFactor, 0.1, 10.0) * 100) + "%");
        else if (block.linePt > 0) paragraph.emplace_back("fo:line-height", pt(block.linePt));
        else if (block.minimumLinePt > 0) paragraph.emplace_back("style:line-height-at-least", pt(block.minimumLinePt));
        if (breakBefore) paragraph.emplace_back("fo:break-before", "page");
        if (block.keepWithNext) paragraph.emplace_back("fo:keep-with-next", "always");
        if (block.background) paragraph.emplace_back("fo:background-color", hex(*block.background));
        if (std::ranges::any_of(block.edges, [](const Edge& value) { return value.widthPt > 0; })) {
            constexpr std::array<std::string_view, 4> sides{"top", "right", "bottom", "left"};
            for (std::size_t side = 0; side < sides.size(); ++side) {
                paragraph.emplace_back(std::format("fo:border-{}", sides[side]), edge(block.edges[side]));
                paragraph.emplace_back(std::format("fo:padding-{}", sides[side]), pt(std::clamp(block.edges[side].spacePt, 0.0, 31.0)));
            }
        }
        if (firstPage_) {
            paragraph.emplace_back("style:page-number", std::to_string(*firstPage_));
            firstPage_.reset();
        }
        return styles.add({"paragraph", std::string(parent), {}, {{"style:paragraph-properties", std::move(paragraph)}}}, "P");
    }

    void paragraph(XmlWriter& xml, StyleSet& styles, const Block& block, std::size_t depth) {
        std::string parent = depth > 0 && inCell_ ? "Table_20_Contents" : "Standard";
        if (inNote_) parent = "Footnote";
        if (block.kind == Block::Kind::Heading) parent = std::format("Heading_20_{}", std::clamp(block.level, 1, 6));
        else if (block.kind == Block::Kind::Code) parent = "Preformatted_20_Text";
        else if (block.kind == Block::Kind::Rule) parent = "Horizontal_20_Line";
        std::vector<std::pair<std::size_t, std::size_t>> pieces;
        std::size_t start = 0;
        for (std::size_t at = 0; at < block.content.size(); ++at) {
            if (block.content[at].kind != Inline::Kind::PageBreak) continue;
            pieces.emplace_back(start, at);
            start = at + 1;
        }
        pieces.emplace_back(start, block.content.size());
        for (std::size_t piece = 0; piece < pieces.size(); ++piece) {
            const bool breakBefore = piece == 0 ? block.pageBreakBefore : true;
            const auto styleName = paragraphStyle(styles, block, breakBefore, parent);
            const bool heading = block.kind == Block::Kind::Heading;
            xml.start(heading ? "text:h" : "text:p").attribute("text:style-name", styleName);
            if (heading) xml.attribute("text:outline-level", std::to_string(std::clamp(block.level, 1, 6)));
            bool space = true;
            inlines(xml, styles, block.content, pieces[piece].first, pieces[piece].second, space, depth, block.kind == Block::Kind::Code);
            xml.end();
        }
    }

    void spaced(XmlWriter& xml, std::string_view text, bool& space) {
        std::string chunk;
        const auto flush = [&] {
            if (!chunk.empty()) xml.text(chunk);
            chunk.clear();
        };
        for (std::size_t at = 0; at < text.size(); ++at) {
            const char letter = text[at];
            if (letter == ' ') {
                if (!space) {
                    chunk += ' ';
                    space = true;
                    continue;
                }
                std::size_t run = 1;
                while (at + run < text.size() && text[at + run] == ' ') ++run;
                flush();
                xml.start("text:s");
                if (run > 1) xml.attribute("text:c", std::to_string(run));
                xml.end();
                at += run - 1;
            } else if (letter == '\t') {
                flush();
                xml.start("text:tab").end();
                space = false;
            } else if (letter == '\n' || letter == '\r') {
                if (letter == '\r' && at + 1 < text.size() && text[at + 1] == '\n') ++at;
                flush();
                xml.start("text:line-break").end();
                space = true;
            } else {
                chunk += letter;
                space = false;
            }
        }
        flush();
    }

    void inlines(XmlWriter& xml, StyleSet& styles, const std::vector<Inline>& content, std::size_t begin, std::size_t end, bool& space,
        std::size_t depth, bool code) {
        std::string openLink;
        for (auto at = begin; at < end; ++at) {
            stop(stop_);
            count();
            const auto& part = content[at];
            const std::string wanted = part.kind != Inline::Kind::Anchor && part.kind != Inline::Kind::Note && safeLink(part.link) ? part.link : std::string();
            if (!part.link.empty() && wanted.empty() && part.kind != Inline::Kind::Anchor) lost(result_, "notice.documents.lost_links");
            if (wanted != openLink) {
                if (!openLink.empty()) xml.end();
                openLink = wanted;
                if (!openLink.empty()) {
                    xml.start("text:a").attribute("xlink:type", "simple").attribute("xlink:href", openLink);
                    xml.attribute("text:style-name", "Internet_20_link");
                }
            }
            auto look = part.style;
            if (code) look.code = false;
            switch (part.kind) {
            case Inline::Kind::Text: {
                if (part.text.empty()) break;
                const auto style = styles.text(look);
                if (!style.empty()) xml.start("text:span").attribute("text:style-name", style);
                spaced(xml, part.text, space);
                if (!style.empty()) xml.end();
                break;
            }
            case Inline::Kind::LineBreak:
                xml.start("text:line-break").end();
                space = true;
                break;
            case Inline::Kind::PageBreak:
                break;
            case Inline::Kind::Anchor:
                if (!part.text.empty() && anchors_.insert(part.text).second) xml.start("text:bookmark").attribute("text:name", part.text).end();
                break;
            case Inline::Kind::PageNumber:
            case Inline::Kind::PageCount: {
                const auto style = styles.text(look);
                if (!style.empty()) xml.start("text:span").attribute("text:style-name", style);
                if (part.kind == Inline::Kind::PageNumber) xml.start("text:page-number").attribute("text:select-page", "current").text("1").end();
                else xml.start("text:page-count").text("1").end();
                if (!style.empty()) xml.end();
                space = false;
                break;
            }
            case Inline::Kind::Note:
                note(xml, styles, part, depth);
                space = false;
                break;
            case Inline::Kind::Image:
                image(xml, styles, part);
                space = false;
                break;
            case Inline::Kind::Math:
                formula(xml, styles, part, space);
                break;
            }
        }
        if (!openLink.empty()) xml.end();
    }

    void note(XmlWriter& xml, StyleSet& styles, const Inline& part, std::size_t depth) {
        if (part.index >= document_.notes.size() || inNote_) {
            if (inNote_) lost(result_, "notice.documents.lost_nested_notes");
            return;
        }
        ++noteCount_;
        xml.start("text:note").attribute("text:id", "ftn" + std::to_string(noteCount_)).attribute("text:note-class", "footnote");
        xml.element("text:note-citation", std::to_string(noteCount_));
        xml.start("text:note-body");
        inNote_ = true;
        const auto& body = document_.notes[part.index];
        if (body.empty()) xml.start("text:p").attribute("text:style-name", "Footnote").end();
        else blocks(xml, styles, body, depth + 1);
        inNote_ = false;
        xml.end().end();
    }

    const Media& media(std::size_t index) {
        if (const auto found = media_.find(index); found != media_.end()) return found->second;
        limit(media_.size() >= maxPictures);
        auto& own = media_[index];
        const auto& picture = document_.pictures[index];
        auto type = pictureType(picture.bytes);
        if (type.empty()) type = picture.type;
        const formats::Bytes* bytes = &picture.bytes;
        std::optional<Picture> converted;
        const bool vector = type == "image/svg+xml" || type == "image/emf" || type == "image/wmf";
        if (!vector) {
            auto prepared = docx_text_detail::wordPicture(picture, stop_);
            if (prepared.converted) {
                converted = std::move(prepared.converted);
                bytes = &converted->bytes;
                type = converted->type;
            }
            own.width = prepared.widthPt;
            own.height = prepared.heightPt;
        }
        const auto extension = imageExtension(type);
        if (extension.empty() || bytes->empty()) {
            lost(result_, "notice.documents.lost_pictures");
            return own;
        }
        own.file = "Pictures/image" + std::to_string(files_.size() + 1) + "." + extension;
        own.ready = true;
        files_.push_back({own.file, type, *bytes});
        return own;
    }

    void image(XmlWriter& xml, StyleSet& styles, const Inline& part) {
        if (part.index >= document_.pictures.size()) return;
        const auto& own = media(part.index);
        if (!own.ready) return;
        double width = part.widthPt, height = part.heightPt;
        if (width <= 0 && height <= 0) {
            width = own.width > 0 ? own.width : 144;
            height = own.height > 0 ? own.height : 108;
        } else if (width <= 0) width = own.height > 0 ? height * own.width / own.height : height;
        else if (height <= 0) height = own.width > 0 ? width * own.height / own.width : width;
        const double widest = std::max(36.0, document_.page.widthPt - document_.page.leftPt - document_.page.rightPt);
        if (width > widest) {
            height *= widest / width;
            width = widest;
        }
        xml.start("draw:frame").attribute("draw:style-name", frameStyle(styles)).attribute("draw:name", "Image" + std::to_string(++frames_))
            .attribute("text:anchor-type", "as-char").attribute("svg:width", pt(std::clamp(width, 1.0, 4000.0)))
            .attribute("svg:height", pt(std::clamp(height, 1.0, 4000.0))).attribute("draw:z-index", "0");
        xml.start("draw:image").attribute("xlink:href", own.file).attribute("xlink:type", "simple").attribute("xlink:show", "embed").attribute("xlink:actuate", "onLoad").end();
        if (!part.text.empty()) xml.element("svg:title", part.text.substr(0, 4096));
        xml.end();
    }

    std::string frameStyle(StyleSet& styles) {
        return styles.add({"graphic", {}, {}, {{"style:graphic-properties", {{"style:vertical-pos", "top"}, {"style:vertical-rel", "baseline"},
            {"style:horizontal-pos", "center"}, {"style:horizontal-rel", "paragraph"}, {"fo:border", "none"}, {"fo:padding", "0pt"}}}}}, "fr");
    }

    void formula(XmlWriter& xml, StyleSet& styles, const Inline& part, bool& space) {
        std::optional<std::string> math;
        if (!part.mathml.empty() && part.mathml.size() < maxContent && objects_.size() < maxPictures) {
            formats::XmlTreeOptions tree;
            tree.maxBytes = maxContent;
            tree.reader.stop = stop_;
            auto parsed = formats::parseXml(formats::asBytes(part.mathml), tree);
            if (parsed && parsed->localName() == "math") {
                auto& root = *parsed;
                std::erase_if(root.attributes, [](const formats::XmlAttribute& attribute) { return attribute.name == "xmlns" || attribute.name.starts_with("xmlns:"); });
                root.name = "math";
                root.attributes.insert(root.attributes.begin(), {"xmlns", {}, "http://www.w3.org/1998/Math/MathML"});
                formats::MemorySink sink(maxContent);
                XmlWriter writer(sink);
                formats::writeXml(writer, root);
                if (writer.finish()) math = std::string(formats::asText(sink.bytes()));
            } else if (!parsed && parsed.cancelled()) throw Failure{parsed.error()};
        }
        if (!math) {
            lost(result_, "notice.documents.lost_formulas");
            const auto style = styles.text(part.style);
            if (!style.empty()) xml.start("text:span").attribute("text:style-name", style);
            spaced(xml, part.text, space);
            if (!style.empty()) xml.end();
            return;
        }
        if (math->find("prefix:") != std::string::npos) lost(result_, "notice.documents.lost_formulas");
        const auto folder = "Object " + std::to_string(objects_.size() + 1);
        objects_.push_back(folder);
        files_.push_back({folder + "/content.xml", "text/xml", formats::Bytes(math->begin(), math->end())});
        const bool display = part.mathml.find("display=\"block\"") != std::string::npos || part.mathml.find("displaystyle=\"true\"") != std::string::npos;
        const double width = std::clamp(static_cast<double>(part.text.size()) * 6.0, 12.0, 400.0);
        xml.start("draw:frame").attribute("draw:style-name", frameStyle(styles)).attribute("draw:name", "Formula" + std::to_string(objects_.size()))
            .attribute("text:anchor-type", "as-char").attribute("svg:width", pt(width)).attribute("svg:height", display ? "20pt" : "14pt")
            .attribute("draw:z-index", "0");
        xml.start("draw:object").attribute("xlink:href", "./" + folder).attribute("xlink:type", "simple").attribute("xlink:show", "embed")
            .attribute("xlink:actuate", "onLoad").end();
        if (!part.text.empty()) xml.element("svg:desc", part.text.substr(0, 4096));
        xml.end();
        space = false;
    }

    void table(XmlWriter& xml, StyleSet& styles, const Block& block, std::size_t depth) {
        limit(depth > maxDepth);
        if (block.rows.empty()) return;
        TableGrid grid;
        std::vector<std::vector<GridSlot>> slots;
        std::size_t columns = 0;
        for (const auto& row : block.rows) {
            stop(stop_);
            slots.push_back(grid.row(row));
            columns = std::max(columns, slots.back().size());
        }
        if (columns == 0) return;
        const double textWidth = std::max(36.0, document_.page.widthPt - document_.page.leftPt - document_.page.rightPt);
        std::vector<double> widths(columns, textWidth / static_cast<double>(columns));
        if (block.columnsPt.size() == columns && std::ranges::all_of(block.columnsPt, [](double width) { return width > 0; })) widths = block.columnsPt;
        double total = 0;
        for (const auto width : widths) total += std::clamp(width, 1.0, 4000.0);
        const auto tableStyle = styles.add({"table", {}, {}, {{"style:table-properties", {{"style:width", pt(std::min(total, 20000.0))}, {"table:align", "margins"}}}}}, "Tb");
        xml.start("table:table").attribute("table:name", "Table" + std::to_string(++tables_)).attribute("table:style-name", tableStyle);
        for (const auto width : widths) {
            const auto columnStyle = styles.add({"table-column", {}, {}, {{"style:table-column-properties", {{"style:column-width", pt(std::clamp(width, 1.0, 4000.0))}}}}}, "Co");
            xml.start("table:table-column").attribute("table:style-name", columnStyle).end();
        }
        std::size_t headers = 0;
        while (headers < block.rows.size() && block.rows[headers].header) ++headers;
        const bool wasCell = inCell_;
        inCell_ = true;
        for (std::size_t rowIndex = 0; rowIndex < block.rows.size(); ++rowIndex) {
            if (rowIndex == 0 && headers > 0) xml.start("table:table-header-rows");
            const auto& row = block.rows[rowIndex];
            xml.start("table:table-row");
            if (row.heightPt > 0) {
                xml.attribute("table:style-name", styles.add({"table-row", {}, {}, {{"style:table-row-properties",
                    {{"style:min-row-height", pt(std::clamp(row.heightPt, 1.0, 4000.0))}}}}}, "R"));
            }
            const auto& rowSlots = slots[rowIndex];
            for (std::size_t column = 0; column < columns; ++column) {
                count();
                const GridSlot slot = column < rowSlots.size() ? rowSlots[column] : GridSlot{};
                if (!slot.cell) {
                    xml.start("table:table-cell").start("text:p").attribute("text:style-name", "Table_20_Contents").end().end();
                    continue;
                }
                if (slot.continued || slot.start != column) {
                    xml.start("table:covered-table-cell").end();
                    continue;
                }
                const auto& own = *slot.cell;
                xml.start("table:table-cell").attribute("office:value-type", "string");
                xml.attribute("table:style-name", cellStyle(styles, own));
                std::size_t span = 1;
                while (column + span < rowSlots.size() && rowSlots[column + span].cell == slot.cell && !rowSlots[column + span].continued) ++span;
                if (span > 1) xml.attribute("table:number-columns-spanned", std::to_string(span));
                const auto down = std::min<std::size_t>(static_cast<std::size_t>(std::max(1, own.rows)), block.rows.size() - rowIndex);
                if (down > 1) xml.attribute("table:number-rows-spanned", std::to_string(down));
                if (own.blocks.empty()) xml.start("text:p").attribute("text:style-name", "Table_20_Contents").end();
                else blocks(xml, styles, own.blocks, depth + 1);
                xml.end();
            }
            xml.end();
            if (headers > 0 && rowIndex + 1 == headers) xml.end();
        }
        inCell_ = wasCell;
        xml.end();
    }

    std::string cellStyle(StyleSet& styles, const Cell& cell) {
        Values values;
        if (cell.background) values.emplace_back("fo:background-color", hex(*cell.background));
        constexpr std::array<std::string_view, 4> sides{"top", "right", "bottom", "left"};
        for (std::size_t side = 0; side < sides.size(); ++side) {
            values.emplace_back(std::format("fo:border-{}", sides[side]), edge(cell.edges[side]));
            values.emplace_back(std::format("fo:padding-{}", sides[side]), pt(std::clamp(cell.paddingPt[side], 0.0, 100.0)));
        }
        if (cell.vertical != Align::Start) values.emplace_back("style:vertical-align", cell.vertical == Align::Center ? "middle" : "bottom");
        return styles.add({"table-cell", {}, {}, {{"style:table-cell-properties", std::move(values)}}}, "C");
    }

    struct ListRecord {
        std::string style;
        std::array<std::optional<int>, 10> numbers;
        bool used = false;
    };

    const Document& document_;
    Converted& result_;
    std::stop_token stop_;
    std::map<std::uint32_t, ListRecord> lists_;
    std::map<std::size_t, Media> media_;
    std::vector<Package> files_;
    std::vector<std::string> objects_;
    std::set<std::string> anchors_;
    std::optional<int> firstPage_;
    std::size_t nodes_ = 0, noteCount_ = 0, frames_ = 0, tables_ = 0;
    bool inNote_ = false, inCell_ = false;
};

}

Result<Converted> writeOdt(const Document& document, const std::filesystem::path& output, const ConvertOptions& options) {
    try {
        stop(options.stop);
        Converted result;
        result.notices = document.notices;
        auto file = take(formats::OutputFile::create(output), writeKey);
        formats::ZipWriter zip(*file);
        OdtWriter(document, result, options.stop).write(zip);
        require(zip.finish(), writeKey);
        stop(options.stop);
        result.output = take(file->commit(), writeKey);
        return result;
    } catch (Failure& failure) {
        return std::move(failure.error);
    } catch (const Error& error) {
        return error;
    } catch (const std::bad_alloc&) {
        return Error{"error.documents.odt_rtf_limit", {}};
    }
}

}
