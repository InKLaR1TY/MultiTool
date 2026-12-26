#include "docx_text.h"
#include "docx_write_detail.h"

#include "formats/zip.h"

#include <map>
#include <set>

namespace mt::documents {
namespace {

using namespace docx_text_detail;
using formats::XmlWriter;

constexpr auto word = "http://schemas.openxmlformats.org/wordprocessingml/2006/main";
constexpr auto office = "http://schemas.openxmlformats.org/officeDocument/2006/relationships";
constexpr auto package = "http://schemas.openxmlformats.org/package/2006/relationships";
constexpr auto mainMime = "application/vnd.openxmlformats-officedocument.wordprocessingml.";
constexpr std::array<std::string_view, 4> sides{"w:top", "w:left", "w:bottom", "w:right"};
constexpr std::array<std::size_t, 4> sideOrder{0, 3, 2, 1};

std::string scaled(double amount, double scale, double low, double high, double fallback = 0) {
    return std::to_string(std::lround(std::clamp(std::isfinite(amount) ? amount : fallback, low, high) * scale));
}

std::string twips(double amount) { return scaled(amount, 20, -31680, 31680); }

std::string rgb(std::uint32_t color) {
    constexpr std::string_view hex = "0123456789ABCDEF";
    std::string result(6, '0');
    for (std::size_t at = result.size(); at > 0;) {
        result[--at] = hex[color & 15];
        color >>= 4;
    }
    return result;
}

void val(XmlWriter& xml, std::string_view name, std::string_view value) { xml.start(name).attribute("w:val", value).end(); }

void namespaces(XmlWriter& xml) {
    xml.attribute("xmlns:w", word).attribute("xmlns:r", office);
    xml.attribute("xmlns:m", "http://schemas.openxmlformats.org/officeDocument/2006/math");
    xml.attribute("xmlns:wp", "http://schemas.openxmlformats.org/drawingml/2006/wordprocessingDrawing");
    xml.attribute("xmlns:a", "http://schemas.openxmlformats.org/drawingml/2006/main");
    xml.attribute("xmlns:pic", "http://schemas.openxmlformats.org/drawingml/2006/picture");
}

void shade(XmlWriter& xml, std::optional<std::uint32_t> color) {
    if (color) xml.start("w:shd").attribute("w:val", "clear").attribute("w:color", "auto").attribute("w:fill", rgb(*color)).end();
}

void borders(XmlWriter& xml, std::string_view name, const std::array<Edge, 4>& edges, bool all = false) {
    if (!all && std::ranges::none_of(edges, [](const auto& edge) { return edge.widthPt > 0; })) return;
    xml.start(name);
    for (std::size_t at = 0; at < sides.size(); ++at) {
        const auto& edge = edges[sideOrder[at]];
        if (edge.widthPt > 0) {
            xml.start(sides[at]).attribute("w:val", "single").attribute("w:sz", scaled(edge.widthPt, 8, 0.25, 12))
                .attribute("w:space", scaled(edge.spacePt, 1, 0, 31)).attribute("w:color", rgb(edge.color)).end();
        } else if (all) val(xml, sides[at], "nil");
    }
    xml.end();
}

std::string_view justification(Align align) {
    if (align == Align::Center) return "center";
    if (align == Align::End) return "right";
    if (align == Align::Justify) return "both";
    return "left";
}

void runProperties(XmlWriter& xml, const TextStyle& style, const TextStyle& defaults, std::string_view language,
    bool linked = false, bool code = false) {
    xml.start("w:rPr");
    if (linked) val(xml, "w:rStyle", "Hyperlink");
    const std::string_view font = !style.font.empty() ? std::string_view(style.font) : code || style.code ? "Consolas" : std::string_view(defaults.font);
    if (!font.empty()) xml.start("w:rFonts").attribute("w:ascii", font).attribute("w:hAnsi", font).attribute("w:eastAsia", font).attribute("w:cs", font).end();
    if (style.bold || defaults.bold) val(xml, "w:b", style.bold ? "1" : "0");
    if (style.italic || defaults.italic) val(xml, "w:i", style.italic ? "1" : "0");
    if (style.smallCaps || defaults.smallCaps) val(xml, "w:smallCaps", style.smallCaps ? "1" : "0");
    if (style.strike || defaults.strike) val(xml, "w:strike", style.strike ? "1" : "0");
    if (style.color) val(xml, "w:color", rgb(*style.color));
    else if (!linked && defaults.color) val(xml, "w:color", "auto");
    if (style.sizePt > 0) val(xml, "w:sz", scaled(style.sizePt, 2, 1, 1638));
    if (style.underline || (!linked && defaults.underline)) val(xml, "w:u", style.underline ? "single" : "none");
    shade(xml, style.background);
    if (style.script != Script::None || defaults.script != Script::None) {
        val(xml, "w:vertAlign", style.script == Script::Superscript ? "superscript" : style.script == Script::Subscript ? "subscript" : "baseline");
    }
    if (!language.empty()) val(xml, "w:lang", language);
    xml.end();
}

void plainRun(XmlWriter& xml, std::string_view text, std::stop_token stop) {
    for (std::size_t at = 0; at < text.size();) {
        checkStop(stop);
        const auto end = text.find_first_of("\t\r\n", at);
        if (end != at) xml.start("w:t").attribute("xml:space", "preserve").text(text.substr(at, end == text.npos ? end : end - at)).end();
        if (end == text.npos) break;
        xml.start(text[end] == '\t' ? "w:tab" : "w:br").end();
        at = end + 1;
        if (text[end] == '\r' && at < text.size() && text[at] == '\n') ++at;
    }
}

struct Relation {
    std::string type, target;
    bool external = false;
    auto operator<=>(const Relation&) const = default;
};

struct Relationships {
    std::map<Relation, std::size_t> ids;

    std::string add(std::string type, std::string target, bool external = false) {
        if (ids.size() >= maxNodes) limit("DOCX relationships");
        const auto id = ids.try_emplace(Relation{std::move(type), std::move(target), external}, ids.size() + 1).first->second;
        return "rId" + std::to_string(id);
    }

    std::string relate(std::string_view type, std::string target, bool external = false) {
        return add(std::string(office) + "/" + std::string(type), std::move(target), external);
    }
};

struct NumberLevel {
    bool ordered;
    int start;
    std::string marker;
};

struct NumberSequence {
    std::array<std::optional<NumberLevel>, 9> levels;
    std::array<std::optional<int>, 9> recent;
};

class Numbering {
public:
    void newPart() { groups_.clear(); }
    void endUnspecified() { groups_.erase(0); }
    bool empty() const { return sequences_.empty(); }

    std::size_t add(const ListItem& item) {
        const auto level = static_cast<std::size_t>(std::clamp(item.level, 0, 8));
        const auto current = std::clamp(item.number, -999999, 999999);
        auto [found, fresh] = groups_.try_emplace(item.list, sequences_.size());
        if (fresh) sequences_.emplace_back();
        auto* sequence = &sequences_[found->second];
        auto marker = pattern(item, current, level, *sequence);
        const auto& own = sequence->levels[level];
        const auto& prior = sequence->recent[level];
        const int expected = prior ? *prior + 1 : own ? own->start : current;
        if (own && (current != expected || own->ordered != item.ordered || own->marker != marker)) {
            found->second = sequences_.size();
            sequences_.emplace_back();
            sequence = &sequences_.back();
            marker = pattern(item, current, level, *sequence);
        }
        if (!sequence->levels[level]) sequence->levels[level] = NumberLevel{item.ordered, current, std::move(marker)};
        sequence->recent[level] = current;
        for (std::size_t index = level + 1; index < 9; ++index) sequence->recent[index].reset();
        return found->second + 1;
    }

    void write(XmlWriter& xml, std::stop_token stop) const {
        xml.start("w:numbering").attribute("xmlns:w", word);
        for (std::size_t id = 0; id < sequences_.size(); ++id) {
            checkStop(stop);
            xml.start("w:abstractNum").attribute("w:abstractNumId", std::to_string(id + 1));
            val(xml, "w:multiLevelType", "multilevel");
            const auto& sequence = sequences_[id];
            auto count = sequence.levels.size();
            while (count > 1 && !sequence.levels[count - 1]) --count;
            for (std::size_t level = 0; level < count; ++level) {
                const auto& own = sequence.levels[level];
                writeLevel(xml, level, own ? *own : NumberLevel{true, 1, "%" + std::to_string(level + 1) + "."});
            }
            xml.end();
        }
        for (std::size_t id = 1; id <= sequences_.size(); ++id) {
            checkStop(stop);
            xml.start("w:num").attribute("w:numId", std::to_string(id));
            val(xml, "w:abstractNumId", std::to_string(id));
            xml.end();
        }
        xml.end();
    }

private:
    static std::string pattern(const ListItem& item, int current, std::size_t level, const NumberSequence& sequence) {
        const std::string own = "%" + std::to_string(level + 1);
        if (item.marker.empty()) return item.ordered ? own + "." : "\xe2\x80\xa2";
        if (item.marker.size() > 128) limit("DOCX list marker");
        if (!item.ordered) return item.marker;
        std::string marker = item.marker;
        const auto digits = std::to_string(current);
        const auto last = marker.rfind(digits);
        if (last == marker.npos || (last > 0 && marker[last - 1] >= '0' && marker[last - 1] <= '9') ||
            (last + digits.size() < marker.size() && marker[last + digits.size()] >= '0' && marker[last + digits.size()] <= '9')) return marker;
        marker.replace(last, digits.size(), own);
        std::string prefix;
        for (std::size_t index = 0; index < level && sequence.recent[index]; ++index) {
            prefix += std::to_string(*sequence.recent[index]) + ".";
        }
        if (!prefix.empty() && last >= prefix.size() && marker.starts_with(prefix)) {
            std::string replacement;
            for (std::size_t index = 0; index < level && sequence.recent[index]; ++index) replacement += "%" + std::to_string(index + 1) + ".";
            marker.replace(0, prefix.size(), replacement);
        }
        return marker;
    }

    static void writeLevel(XmlWriter& xml, std::size_t level, const NumberLevel& value) {
        const auto indent = std::to_string((level + 1) * 360);
        xml.start("w:lvl").attribute("w:ilvl", std::to_string(level));
        val(xml, "w:start", std::to_string(value.start));
        val(xml, "w:numFmt", value.ordered ? "decimal" : "bullet");
        val(xml, "w:lvlText", value.marker);
        val(xml, "w:lvlJc", "left");
        xml.start("w:pPr").start("w:tabs").start("w:tab").attribute("w:val", "num").attribute("w:pos", indent).end().end();
        xml.start("w:ind").attribute("w:left", indent).attribute("w:hanging", "360").end().end();
        if (!value.ordered) xml.start("w:rPr").start("w:rFonts").attribute("w:ascii", "Arial").attribute("w:hAnsi", "Arial").end().end();
        xml.end();
    }

    std::map<std::uint32_t, std::size_t> groups_;
    std::vector<NumberSequence> sequences_;
};

struct Part {
    Relationships links;
    bool body = false;
};

struct HeaderPart {
    const std::vector<Block>* blocks;
    std::string file, root, type, relation;
    bool first;
};

struct Media {
    std::string file;
    double width = 0, height = 0;
};

struct TableSlot {
    const Cell* cell = nullptr;
    std::size_t column = 0, span = 1;
    int merge = 0;
};

struct ActiveCell {
    const Cell* cell = nullptr;
    std::size_t until = 0;
};

class DocxWriter {
public:
    DocxWriter(const Document& document, formats::ZipWriter& zip, std::stop_token stop) : document_(document), zip_(zip), stop_(stop) {}

    std::vector<Notice> write() {
        checkStop(stop_);
        if (document_.pictures.size() > maxPictures || document_.notes.size() > maxNodes) limit("DOCX parts");
        Part main;
        main.body = true;
        main.links.relate("styles", "styles.xml");
        main.links.relate("settings", "settings.xml");
        if (!document_.notes.empty()) main.links.relate("footnotes", "footnotes.xml");
        writeHeaders(main);
        numbering_.newPart();
        xmlPart("word/document.xml", mime("document.main"), [&](XmlWriter& xml) {
            xml.start("w:document");
            namespaces(xml);
            xml.start("w:body");
            blocks(xml, main, document_.blocks, 0);
            if (document_.blocks.empty()) xml.start("w:p").end();
            section(xml);
            xml.end().end();
        });
        if (!document_.notes.empty()) writeNotes();
        if (!numbering_.empty()) {
            main.links.relate("numbering", "numbering.xml");
            xmlPart("word/numbering.xml", mime("numbering"), [&](XmlWriter& xml) { numbering_.write(xml, stop_); });
        }
        writeStyles();
        xmlPart("word/settings.xml", mime("settings"), [&](XmlWriter& xml) {
            xml.start("w:settings").attribute("xmlns:w", word);
            if (document_.hyphenation) val(xml, "w:autoHyphenation", "1");
            if (!document_.notes.empty()) {
                xml.start("w:footnotePr").start("w:footnote").attribute("w:id", "-1").end().start("w:footnote").attribute("w:id", "0").end().end();
            }
            xml.end();
        });
        writeProperties();
        relationships("word/_rels/document.xml.rels", main.links);
        Relationships root;
        root.relate("officeDocument", "word/document.xml");
        root.add(std::string(package) + "/metadata/core-properties", "docProps/core.xml");
        relationships("_rels/.rels", root);
        contentTypes();
        return {notices_.begin(), notices_.end()};
    }

private:
    static std::string mime(std::string_view kind) { return std::string(mainMime) + std::string(kind) + "+xml"; }

    void notice(std::string key) { notices_.insert({std::move(key), {}}); }

    void visit(std::size_t depth, std::size_t count = 1) {
        checkStop(stop_);
        if (depth > maxDepth || count > maxNodes - nodes_) limit("DOCX model");
        nodes_ += count;
    }

    void add(std::string_view name, formats::ByteView bytes, formats::ZipMethod method) {
        checkStop(stop_);
        formats::ZipAddOptions options;
        options.method = method;
        options.stop = stop_;
        if (auto status = zip_.add(name, bytes, options); !status) {
            if (status.cancelled()) throw status.error();
            throw Error{"error.documents.write_docx", status.error().detail};
        }
    }

    template<class Render>
    void xmlPart(std::string name, std::string contentType, Render render) {
        checkStop(stop_);
        formats::MemorySink bytes(maxPartBytes);
        XmlWriter xml(bytes, {.standalone = true});
        render(xml);
        if (auto status = xml.finish(); !status) throw Error{"error.documents.write_docx", status.error().detail};
        if (xml.replacedCharacters()) notice("notice.documents.text_replacement");
        add(name, bytes.bytes(), formats::ZipMethod::Deflate);
        if (!contentType.empty()) types_.emplace(std::move(name), std::move(contentType));
    }

    void relationships(std::string name, const Relationships& links) {
        if (links.ids.empty()) return;
        xmlPart(std::move(name), {}, [&](XmlWriter& xml) {
            xml.start("Relationships").attribute("xmlns", std::string(package));
            for (const auto& [relation, id] : links.ids) {
                checkStop(stop_);
                xml.start("Relationship").attribute("Id", "rId" + std::to_string(id)).attribute("Type", relation.type).attribute("Target", relation.target);
                if (relation.external) xml.attribute("TargetMode", "External");
                xml.end();
            }
            xml.end();
        });
    }

    void contentTypes() {
        xmlPart("[Content_Types].xml", {}, [&](XmlWriter& xml) {
            xml.start("Types").attribute("xmlns", "http://schemas.openxmlformats.org/package/2006/content-types");
            xml.start("Default").attribute("Extension", "rels").attribute("ContentType", "application/vnd.openxmlformats-package.relationships+xml").end();
            xml.start("Default").attribute("Extension", "xml").attribute("ContentType", "application/xml").end();
            for (const auto& [name, type] : types_) {
                checkStop(stop_);
                xml.start("Override").attribute("PartName", "/" + name).attribute("ContentType", type).end();
            }
            xml.end();
        });
    }

    void writeProperties() {
        xmlPart("docProps/core.xml", "application/vnd.openxmlformats-package.core-properties+xml", [&](XmlWriter& xml) {
            xml.start("cp:coreProperties").attribute("xmlns:cp", "http://schemas.openxmlformats.org/package/2006/metadata/core-properties")
                .attribute("xmlns:dc", "http://purl.org/dc/elements/1.1/");
            if (!document_.title.empty()) xml.element("dc:title", document_.title);
            if (!document_.author.empty()) xml.element("dc:creator", document_.author);
            if (!document_.language.empty()) xml.element("dc:language", document_.language);
            xml.end();
        });
    }

    void writeStyles();
    void writeHeaders(Part& main);
    void writeNotes();
    void section(XmlWriter& xml);
    void blocks(XmlWriter& xml, Part& part, const std::vector<Block>& values, std::size_t depth);
    void paragraph(XmlWriter& xml, Part& part, const Block& block, bool noteMark = false);
    void paragraphProperties(XmlWriter& xml, const Block& block);
    void inlineValue(XmlWriter& xml, Part& part, const Inline& value, bool code);
    void drawing(XmlWriter& xml, Part& part, const Inline& value, const Media& media);
    const Media& media(std::size_t index);
    void table(XmlWriter& xml, Part& part, const Block& block, std::size_t depth);
    void cell(XmlWriter& xml, Part& part, const TableSlot& slot, double width, std::size_t depth);
    std::vector<std::vector<TableSlot>> grid(const Block& block, std::size_t& columns);
    std::string bookmark(std::string_view name);

    const Document& document_;
    formats::ZipWriter& zip_;
    std::stop_token stop_;
    Numbering numbering_;
    std::map<std::string, std::string> types_, bookmarks_;
    std::map<std::size_t, Media> media_;
    std::vector<HeaderPart> headers_;
    std::set<std::string, std::less<>> emitted_;
    std::set<Notice, decltype([](const Notice& a, const Notice& b) { return a.key < b.key; })> notices_;
    std::size_t nodes_ = 0, drawingId_ = 0, markId_ = 0;
    std::uint64_t imageBytes_ = 0;
};

void DocxWriter::writeStyles() {
    xmlPart("word/styles.xml", mime("styles"), [&](XmlWriter& xml) {
        xml.start("w:styles").attribute("xmlns:w", word);
        xml.start("w:docDefaults").start("w:rPrDefault");
        runProperties(xml, document_.text, {}, document_.language);
        xml.end().end();
        const auto style = [&](std::string_view id, std::string_view type, std::string_view name, bool defaults = false) {
            xml.start("w:style").attribute("w:type", type).attribute("w:styleId", id);
            if (defaults) xml.attribute("w:default", "1");
            val(xml, "w:name", name);
        };
        style("Normal", "paragraph", "Normal", true);
        xml.end();
        for (int level = 1; level <= 6; ++level) {
            style("Heading" + std::to_string(level), "paragraph", "heading " + std::to_string(level));
            val(xml, "w:basedOn", "Normal");
            val(xml, "w:next", "Normal");
            xml.start("w:qFormat").end().start("w:pPr");
            val(xml, "w:outlineLvl", std::to_string(level - 1));
            xml.end().end();
        }
        style("List", "paragraph", "List");
        val(xml, "w:basedOn", "Normal");
        xml.end();
        style("Hyperlink", "character", "Hyperlink");
        TextStyle hyperlink;
        hyperlink.color = 0x0563c1;
        hyperlink.underline = true;
        runProperties(xml, hyperlink, {}, {});
        xml.end();
        style("FootnoteReference", "character", "footnote reference");
        TextStyle reference;
        reference.script = Script::Superscript;
        runProperties(xml, reference, {}, {});
        xml.end();
        style("TableGrid", "table", "Table Grid");
        xml.start("w:tblPr").start("w:tblBorders");
        for (const auto name : {"w:top", "w:left", "w:bottom", "w:right", "w:insideH", "w:insideV"}) {
            xml.start(name).attribute("w:val", "single").attribute("w:sz", "4").attribute("w:color", "auto").end();
        }
        xml.end().end().end().end();
    });
}

void DocxWriter::writeHeaders(Part& main) {
    const auto addHeader = [&](const std::vector<Block>& values, std::string_view type, std::string root, bool first) {
        if (values.empty()) return;
        const std::string name = std::string(type) + (first ? "2.xml" : "1.xml");
        headers_.push_back({&values, name, std::move(root), std::string(type), main.links.relate(type, name), first});
    };
    addHeader(document_.header, "header", "w:hdr", false);
    addHeader(document_.footer, "footer", "w:ftr", false);
    if (document_.page.ownFirst) {
        addHeader(document_.firstHeader, "header", "w:hdr", true);
        addHeader(document_.firstFooter, "footer", "w:ftr", true);
    }
    for (const auto& header : headers_) {
        Part part;
        numbering_.newPart();
        xmlPart("word/" + header.file, mime(header.type), [&](XmlWriter& xml) {
            xml.start(header.root);
            namespaces(xml);
            blocks(xml, part, *header.blocks, 0);
            xml.end();
        });
        relationships("word/_rels/" + header.file + ".rels", part.links);
    }
}

void DocxWriter::writeNotes() {
    Part part;
    numbering_.newPart();
    xmlPart("word/footnotes.xml", mime("footnotes"), [&](XmlWriter& xml) {
        xml.start("w:footnotes");
        namespaces(xml);
        for (const auto& [id, key] : {std::pair{"-1", "separator"}, {"0", "continuationSeparator"}}) {
            xml.start("w:footnote").attribute("w:type", key).attribute("w:id", id).start("w:p").start("w:r");
            xml.start(std::string("w:") + key).end().end().end().end();
        }
        for (std::size_t index = 0; index < document_.notes.size(); ++index) {
            visit(0);
            const auto& note = document_.notes[index];
            xml.start("w:footnote").attribute("w:id", std::to_string(index + 1));
            const bool separate = note.empty() || note.front().kind == Block::Kind::Table;
            if (separate) paragraph(xml, part, Block{}, true);
            for (std::size_t at = 0; at < note.size(); ++at) {
                visit(1);
                if (note[at].kind == Block::Kind::Table) table(xml, part, note[at], 2);
                else paragraph(xml, part, note[at], at == 0 && !separate);
            }
            xml.end();
        }
        xml.end();
    });
    relationships("word/_rels/footnotes.xml.rels", part.links);
}

void DocxWriter::section(XmlWriter& xml) {
    const auto& page = document_.page;
    xml.start("w:sectPr");
    for (const auto type : {"header", "footer"}) for (const auto& header : headers_) {
        if (header.type == type) {
            xml.start(header.type == "header" ? "w:headerReference" : "w:footerReference")
                .attribute("w:type", header.first ? "first" : "default").attribute("r:id", header.relation).end();
        }
    }
    xml.start("w:pgSz").attribute("w:w", scaled(page.widthPt, 20, 72, 3168, 595.3))
        .attribute("w:h", scaled(page.heightPt, 20, 72, 3168, 841.9));
    if (page.widthPt > page.heightPt) xml.attribute("w:orient", "landscape");
    xml.end().start("w:pgMar").attribute("w:top", scaled(page.topPt, 20, 0, 1584, 56.7))
        .attribute("w:right", scaled(page.rightPt, 20, 0, 1584, 42.5))
        .attribute("w:bottom", scaled(page.bottomPt, 20, 0, 1584, 56.7))
        .attribute("w:left", scaled(page.leftPt, 20, 0, 1584, 85))
        .attribute("w:header", scaled(page.headerPt, 20, 0, 1584, 35.4))
        .attribute("w:footer", scaled(page.footerPt, 20, 0, 1584, 35.4)).attribute("w:gutter", "0").end();
    if (page.firstNumber) xml.start("w:pgNumType").attribute("w:start", std::to_string(std::clamp(*page.firstNumber, 0, 1000000))).end();
    if (page.ownFirst) xml.start("w:titlePg").end();
    xml.end();
}

void DocxWriter::blocks(XmlWriter& xml, Part& part, const std::vector<Block>& values, std::size_t depth) {
    for (const auto& value : values) {
        visit(depth);
        if (!value.item) numbering_.endUnspecified();
        if (value.kind == Block::Kind::Table) table(xml, part, value, depth + 1);
        else paragraph(xml, part, value);
    }
}

void DocxWriter::paragraphProperties(XmlWriter& xml, const Block& block) {
    xml.start("w:pPr");
    if (block.kind == Block::Kind::Heading) val(xml, "w:pStyle", "Heading" + std::to_string(std::clamp(block.level, 1, 6)));
    else if (block.item) val(xml, "w:pStyle", "List");
    if (block.keepWithNext) xml.start("w:keepNext").end();
    if (block.pageBreakBefore) xml.start("w:pageBreakBefore").end();
    if (block.item) {
        if (block.item->level < 0 || block.item->level > 8) notice("notice.documents.deep_list");
        xml.start("w:numPr");
        val(xml, "w:ilvl", std::to_string(std::clamp(block.item->level, 0, 8)));
        val(xml, "w:numId", std::to_string(numbering_.add(*block.item)));
        xml.end();
    }
    auto edges = block.edges;
    if (block.kind == Block::Kind::Rule && edges[2].widthPt <= 0) edges[2] = {0.75, 0x808080, 0};
    borders(xml, "w:pBdr", edges);
    shade(xml, block.background);
    if (block.leaderTab) {
        const auto& page = document_.page;
        const auto position = page.widthPt - page.leftPt - page.rightPt - block.leftPt - block.rightPt;
        xml.start("w:tabs").start("w:tab").attribute("w:val", "right").attribute("w:leader", "dot")
            .attribute("w:pos", scaled(position, 20, 1, 1584, 432)).end().end();
    }
    xml.start("w:spacing").attribute("w:before", scaled(block.beforePt, 20, 0, 1584)).attribute("w:after", scaled(block.afterPt, 20, 0, 1584));
    if (block.linePt > 0) xml.attribute("w:line", scaled(block.linePt, 20, 0.1, 1584)).attribute("w:lineRule", "exact");
    else if (block.minimumLinePt > 0) xml.attribute("w:line", scaled(block.minimumLinePt, 20, 0.1, 1584)).attribute("w:lineRule", "atLeast");
    else if (block.lineFactor > 0) xml.attribute("w:line", scaled(block.lineFactor, 240, 0.1, 20)).attribute("w:lineRule", "auto");
    xml.end();
    const double left = block.leftPt + std::clamp(block.quote, 0, 20) * 18.0;
    if (!block.item || left != 0 || block.rightPt != 0 || block.firstPt != 0) {
        xml.start("w:ind").attribute("w:left", twips(left)).attribute("w:right", twips(block.rightPt));
        xml.attribute(block.firstPt < 0 ? "w:hanging" : "w:firstLine", twips(std::abs(block.firstPt))).end();
    }
    val(xml, "w:jc", justification(block.align));
    if (block.content.size() == 1 && block.content.front().kind == Inline::Kind::Text && block.content.front().text.empty()) {
        runProperties(xml, block.content.front().style, document_.text, {}, false, block.kind == Block::Kind::Code);
    }
    xml.end();
}

void DocxWriter::paragraph(XmlWriter& xml, Part& part, const Block& block, bool noteMark) {
    xml.start("w:p");
    paragraphProperties(xml, block);
    if (noteMark) {
        xml.start("w:r").start("w:rPr");
        val(xml, "w:rStyle", "FootnoteReference");
        xml.end().start("w:footnoteRef").end().end();
    }
    visit(0, block.content.size());
    for (const auto& value : block.content) {
        checkStop(stop_);
        inlineValue(xml, part, value, block.kind == Block::Kind::Code);
    }
    xml.end();
}

std::string DocxWriter::bookmark(std::string_view name) {
    if (name.empty()) return {};
    if (name.size() > 4096) limit("DOCX bookmark");
    auto [found, fresh] = bookmarks_.try_emplace(std::string(name));
    if (fresh) {
        const auto letter = [](char c) { return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z'); };
        const bool safe = name.size() <= 40 && !asciiLower(name.substr(0, 3)).starts_with("mt_") && (letter(name.front()) || name.front() == '_') &&
            std::ranges::all_of(name, [&](char c) { return letter(c) || (c >= '0' && c <= '9') || c == '_'; });
        found->second = safe ? std::string(name) : "MT_" + std::to_string(bookmarks_.size());
    }
    return found->second;
}

void DocxWriter::inlineValue(XmlWriter& xml, Part& part, const Inline& value, bool code) {
    if (value.text.size() > maxPartBytes || value.style.font.size() > 4096) limit("DOCX run bytes");
    if (value.kind == Inline::Kind::Anchor) {
        const auto name = bookmark(value.text);
        if (name.empty() || !emitted_.insert(asciiLower(name)).second) return;
        const auto id = std::to_string(markId_++);
        xml.start("w:bookmarkStart").attribute("w:id", id).attribute("w:name", name).end();
        xml.start("w:bookmarkEnd").attribute("w:id", id).end();
        return;
    }
    if (value.kind == Inline::Kind::Math) {
        if (writeMath(xml, value, stop_)) return;
        notice("notice.documents.formula_text");
    }
    const bool field = value.kind == Inline::Kind::PageNumber || value.kind == Inline::Kind::PageCount;
    if (field) xml.start("w:fldSimple").attribute("w:instr", value.kind == Inline::Kind::PageNumber ? " PAGE " : " NUMPAGES ");
    bool hyperlink = false;
    if (!value.link.empty()) {
        if (safeLink(value.link) && !field) {
            xml.start("w:hyperlink");
            if (value.link.starts_with('#')) xml.attribute("w:anchor", bookmark(std::string_view(value.link).substr(1)));
            else xml.attribute("r:id", part.links.relate("hyperlink", value.link, true));
            hyperlink = true;
        } else notice("notice.documents.unsupported_link");
    }
    xml.start("w:r");
    if (value.kind == Inline::Kind::Note && part.body && value.index < document_.notes.size()) {
        xml.start("w:rPr");
        val(xml, "w:rStyle", "FootnoteReference");
        xml.end();
    } else runProperties(xml, value.style, document_.text, {}, hyperlink, code);
    switch (value.kind) {
    case Inline::Kind::LineBreak: xml.start("w:br").end(); break;
    case Inline::Kind::PageBreak: xml.start("w:br").attribute("w:type", "page").end(); break;
    case Inline::Kind::PageNumber:
    case Inline::Kind::PageCount: xml.element("w:t", "1"); break;
    case Inline::Kind::Image: {
        const auto& picture = media(value.index);
        if (picture.file.empty()) plainRun(xml, value.text, stop_);
        else drawing(xml, part, value, picture);
        break;
    }
    case Inline::Kind::Note:
        if (part.body && value.index < document_.notes.size()) xml.start("w:footnoteReference").attribute("w:id", std::to_string(value.index + 1)).end();
        else {
            notice("notice.documents.note_lost");
            plainRun(xml, value.text, stop_);
        }
        break;
    default: plainRun(xml, value.text, stop_); break;
    }
    xml.end();
    if (hyperlink) xml.end();
    if (field) xml.end();
}

const Media& DocxWriter::media(std::size_t index) {
    auto [found, fresh] = media_.try_emplace(index);
    if (!fresh) return found->second;
    if (index >= document_.pictures.size()) {
        notice("notice.documents.broken_picture");
        return found->second;
    }
    const auto& input = document_.pictures[index];
    if (input.bytes.size() > maxPartBytes || input.bytes.size() > (std::uint64_t{1} << 30) - imageBytes_) {
        notice("notice.documents.large_picture");
        return found->second;
    }
    const auto picture = wordPicture(input, stop_);
    if (picture.extension.empty()) {
        notice("notice.documents.docx_picture");
        return found->second;
    }
    const auto& ready = picture.converted ? *picture.converted : input;
    if (ready.bytes.size() > maxPartBytes || ready.bytes.size() > (std::uint64_t{1} << 30) - imageBytes_) {
        notice("notice.documents.large_picture");
        return found->second;
    }
    imageBytes_ += ready.bytes.size();
    const auto path = "media/image" + std::to_string(index + 1) + "." + picture.extension;
    add("word/" + path, ready.bytes, formats::ZipMethod::Stored);
    types_.emplace("word/" + path, picture.extension == "jpg" ? "image/jpeg" : "image/" + picture.extension);
    found->second = {path, picture.widthPt, picture.heightPt};
    return found->second;
}

void DocxWriter::drawing(XmlWriter& xml, Part& part, const Inline& value, const Media& mediaValue) {
    auto width = std::isfinite(value.widthPt) ? value.widthPt : 0;
    auto height = std::isfinite(value.heightPt) ? value.heightPt : 0;
    if (width <= 0 && height <= 0) {
        width = mediaValue.width;
        height = mediaValue.height;
        const auto maxWidth = document_.page.widthPt - document_.page.leftPt - document_.page.rightPt;
        const auto maxHeight = document_.page.heightPt - document_.page.topPt - document_.page.bottomPt;
        const auto factor = std::min({1.0, std::max(1.0, maxWidth) / width, std::max(1.0, maxHeight) / height});
        width *= factor;
        height *= factor;
    } else if (width <= 0) width = height * mediaValue.width / mediaValue.height;
    else if (height <= 0) height = width * mediaValue.height / mediaValue.width;
    const auto cx = scaled(width, 12700, 0.1, 4000, 72), cy = scaled(height, 12700, 0.1, 4000, 72);
    const auto id = std::to_string(++drawingId_);
    const auto name = "Picture " + id;
    xml.start("w:drawing").start("wp:inline").start("wp:extent").attribute("cx", cx).attribute("cy", cy).end()
        .start("wp:docPr").attribute("id", id).attribute("name", name).attribute("descr", value.text.substr(0, 4096)).end();
    xml.start("a:graphic").start("a:graphicData").attribute("uri", "http://schemas.openxmlformats.org/drawingml/2006/picture").start("pic:pic");
    xml.start("pic:nvPicPr").start("pic:cNvPr").attribute("id", "0").attribute("name", name).end().start("pic:cNvPicPr").end().end();
    xml.start("pic:blipFill").start("a:blip").attribute("r:embed", part.links.relate("image", mediaValue.file)).end()
        .start("a:stretch").start("a:fillRect").end().end().end();
    xml.start("pic:spPr").start("a:xfrm").start("a:off").attribute("x", "0").attribute("y", "0").end()
        .start("a:ext").attribute("cx", cx).attribute("cy", cy).end().end()
        .start("a:prstGeom").attribute("prst", "rect").start("a:avLst").end().end().end();
    xml.end().end().end().end().end();
}

std::vector<std::vector<TableSlot>> DocxWriter::grid(const Block& block, std::size_t& columns) {
    std::array<ActiveCell, maxColumns> active{};
    std::vector<std::vector<TableSlot>> result;
    columns = std::max<std::size_t>(1, block.columnsPt.size());
    if (columns > maxColumns || block.rows.size() > maxNodes - nodes_) limit("DOCX table");
    for (std::size_t at = 0; at < block.rows.size(); ++at) {
        visit(0);
        const auto& row = block.rows[at];
        visit(0, row.cells.size());
        auto& slots = result.emplace_back();
        std::size_t index = 0;
        for (std::size_t column = 0; column < maxColumns;) {
            const auto& merge = active[column];
            if (merge.until > at) {
                const auto span = static_cast<std::size_t>(merge.cell->columns);
                slots.push_back({merge.cell, column, span, 2});
                column += span;
            } else if (index < row.cells.size()) {
                const auto& cell = row.cells[index++];
                const auto span = static_cast<std::size_t>(std::max(1, cell.columns));
                if (span > maxColumns - column) limit("DOCX table columns");
                for (auto crossed = column + 1; crossed < column + span; ++crossed) {
                    if (active[crossed].until > at) limit("DOCX overlapping table spans");
                }
                const auto rows = static_cast<std::size_t>(std::max(1, cell.rows));
                const auto length = std::min(rows, block.rows.size() - at);
                if (rows != length) notice("notice.documents.table_span");
                slots.push_back({&cell, column, span, length > 1 ? 1 : 0});
                if (length > 1) active[column] = {&cell, at + length};
                column += span;
            } else {
                const auto next = std::find_if(active.begin() + column + 1, active.end(), [at](const auto& entry) { return entry.until > at; });
                if (next == active.end()) break;
                const auto start = static_cast<std::size_t>(next - active.begin());
                slots.push_back({nullptr, column, start - column, 0});
                column = start;
            }
            columns = std::max(columns, column);
        }
        if (index < row.cells.size()) limit("DOCX table columns");
        visit(0, slots.size());
    }
    return result;
}

void DocxWriter::table(XmlWriter& xml, Part& part, const Block& block, std::size_t depth) {
    visit(depth);
    if (block.rows.empty()) {
        notice("notice.documents.table_span");
        xml.start("w:p").end();
        return;
    }
    std::size_t columns = 0;
    const auto rows = grid(block, columns);
    std::vector<double> widths(columns);
    double specified = 0;
    for (std::size_t at = 0; at < block.columnsPt.size(); ++at) {
        const auto width = block.columnsPt[at];
        if (std::isfinite(width) && width > 0) widths[at] = std::clamp(width, 0.05, 4000.0);
        specified += widths[at];
    }
    const auto pageWidth = document_.page.widthPt - document_.page.leftPt - document_.page.rightPt - std::max(0.0, block.leftPt);
    const auto missing = std::ranges::count(widths, 0.0);
    if (missing) for (auto& width : widths) if (width == 0) {
        const auto available = (std::isfinite(pageWidth) ? pageWidth : 468) - specified;
        width = std::max(1.0, available / static_cast<double>(missing));
    }
    std::vector<double> sum{0};
    for (const auto width : widths) sum.push_back(sum.back() + width);
    xml.start("w:tbl").start("w:tblPr");
    val(xml, "w:tblStyle", "TableGrid");
    xml.start("w:tblW").attribute("w:type", "dxa").attribute("w:w", scaled(sum.back(), 20, 1, 31680)).end();
    val(xml, "w:jc", block.align == Align::Justify ? "left" : justification(block.align));
    if (block.leftPt != 0) xml.start("w:tblInd").attribute("w:type", "dxa").attribute("w:w", twips(block.leftPt)).end();
    borders(xml, "w:tblBorders", block.edges);
    shade(xml, block.background);
    xml.start("w:tblLayout").attribute("w:type", "fixed").end().end();
    xml.start("w:tblGrid");
    for (const auto width : widths) xml.start("w:gridCol").attribute("w:w", scaled(width, 20, 0.05, 4000)).end();
    xml.end();
    for (std::size_t at = 0; at < rows.size(); ++at) {
        checkStop(stop_);
        const auto& row = block.rows[at];
        xml.start("w:tr");
        if (row.header || row.heightPt > 0) {
            xml.start("w:trPr");
            if (row.heightPt > 0) xml.start("w:trHeight").attribute("w:val", scaled(row.heightPt, 20, 0.05, 1584)).attribute("w:hRule", "atLeast").end();
            if (row.header) xml.start("w:tblHeader").end();
            xml.end();
        }
        std::size_t end = 0;
        for (const auto& slot : rows[at]) {
            end = slot.column + slot.span;
            cell(xml, part, slot, sum[end] - sum[slot.column], depth);
        }
        if (end < columns) cell(xml, part, {nullptr, end, columns - end, 0}, sum.back() - sum[end], depth);
        xml.end();
    }
    xml.end();
}

void DocxWriter::cell(XmlWriter& xml, Part& part, const TableSlot& slot, double width, std::size_t depth) {
    checkStop(stop_);
    const Cell empty;
    const auto& value = slot.cell ? *slot.cell : empty;
    xml.start("w:tc").start("w:tcPr");
    xml.start("w:tcW").attribute("w:type", "dxa").attribute("w:w", scaled(width, 20, 0.05, 31680)).end();
    if (slot.span > 1) val(xml, "w:gridSpan", std::to_string(slot.span));
    if (slot.merge) val(xml, "w:vMerge", slot.merge == 1 ? "restart" : "continue");
    borders(xml, "w:tcBorders", value.edges, true);
    shade(xml, value.background);
    xml.start("w:tcMar");
    for (std::size_t at = 0; at < sides.size(); ++at) {
        xml.start(sides[at]).attribute("w:type", "dxa").attribute("w:w", scaled(value.paddingPt[sideOrder[at]], 20, 0, 200)).end();
    }
    xml.end();
    val(xml, "w:vAlign", value.vertical == Align::Center ? "center" : value.vertical == Align::End ? "bottom" : "top");
    xml.end();
    if (slot.merge != 2 && !value.blocks.empty()) {
        blocks(xml, part, value.blocks, depth + 1);
        if (value.blocks.back().kind == Block::Kind::Table) xml.start("w:p").end();
    } else xml.start("w:p").end();
    xml.end();
}

}

Result<Converted> writeDocx(const Document& document, const std::filesystem::path& path, std::stop_token stop) {
    try {
        checkStop(stop);
        auto output = formats::OutputFile::create(path);
        if (!output) return Error{"error.documents.write_docx", output.error().detail};
        formats::ZipWriter packageWriter(**output);
        auto notices = DocxWriter(document, packageWriter, stop).write();
        if (auto status = packageWriter.finish(); !status) return Error{"error.documents.write_docx", status.error().detail};
        checkStop(stop);
        auto committed = (*output)->commit();
        if (!committed) return committed.error();
        return Converted{std::move(*committed), std::move(notices)};
    } catch (const Error& error) {
        return error;
    } catch (const std::bad_alloc&) {
        return Error{"error.documents.structure_limit", {}};
    }
}

}
