#include "books_detail.h"

#include "formats/html.h"

#include <algorithm>
#include <set>

namespace mt::documents {
namespace {

using namespace books;
using formats::HtmlNode;

constexpr std::string_view invalid = "error.documents.not_epub";

std::string_view attr(const HtmlNode& node, std::string_view name) {
    return node.attribute(name).value_or(std::string_view{});
}

bool semantic(const HtmlNode& node, std::string_view value) {
    return word(attr(node, "epub:type"), value);
}

bool bookRole(const HtmlNode& node, std::string_view value) {
    return semantic(node, value) || word(attr(node, "class"), value);
}

bool hidden(const HtmlNode& node) {
    return node.name == "script" || node.name == "style" || node.name == "template" || node.name == "iframe"
        || node.name == "object" || node.name == "audio" || node.name == "video" || node.attribute("hidden").has_value();
}

int heading(const HtmlNode& node) {
    return node.name.size() == 2 && node.name[0] == 'h' && node.name[1] >= '1' && node.name[1] <= '6' ? node.name[1] - '0' : 0;
}

bool container(const HtmlNode& node) {
    const auto& tag = node.name;
    return tag == "div" || tag == "section" || tag == "article" || tag == "main" || tag == "header" || tag == "footer"
        || tag == "figure" || tag == "aside" || tag == "blockquote" || tag == "dd" || tag == "dl" || tag == "nav";
}

bool noteNode(const HtmlNode& node) {
    return !attr(node, "id").empty() && (bookRole(node, "footnote") || bookRole(node, "endnote") || semantic(node, "rearnote")
        || attr(node, "role") == "doc-footnote" || attr(node, "role") == "doc-endnote");
}

std::string_view imageUrl(const HtmlNode& node) {
    if (const auto source = node.attribute("src")) return *source;
    return node.attribute("href").value_or(attr(node, "xlink:href"));
}

const HtmlNode* firstHeading(const HtmlNode& node) {
    if (hidden(node) || noteNode(node)) return nullptr;
    if (heading(node)) return &node;
    for (const auto& child : node.children) if (const auto* result = firstHeading(child)) return result;
    return nullptr;
}

struct Item {
    std::string path;
    std::string_view media, properties;
};

struct Label {
    std::string text;
    int level = 1;
};

class EpubReader {
public:
    EpubReader(formats::ZipReader zip, const ReadOptions& options) : zip_(std::move(zip)), options_(options), pictures_(document_, options) {}

    static bool onlyFonts(const formats::XmlNode& node) {
        if (node.localName() == "CipherReference") {
            const auto address = books::attr(node, "URI");
            const auto dot = address.rfind('.');
            auto type = dot == address.npos ? std::string{} : std::string(address.substr(dot + 1));
            std::ranges::transform(type, type.begin(), [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c; });
            return type == "ttf" || type == "otf" || type == "woff" || type == "woff2" || type == "ttc";
        }
        return std::ranges::all_of(node.children, onlyFonts);
    }

    Document read() {
        if (zip_.find("META-INF/encryption.xml") && !onlyFonts(readXml("META-INF/encryption.xml"))) fail("error.documents.book_encrypted");
        const auto containerXml = readXml("META-INF/container.xml");
        if (containerXml.localName() != "container") fail(invalid);
        const auto* files = containerXml.child("rootfiles");
        if (!files) fail(invalid);
        std::optional<Address> package;
        for (const auto& file : files->children) {
            const auto type = books::attr(file, "media-type");
            if (file.localName() != "rootfile" || (!type.empty() && type != "application/oebps-package+xml")) continue;
            package = resolve({}, books::attr(file, "full-path"));
            if (package && package->id.empty()) break;
            package.reset();
        }
        if (!package) fail(invalid);
        const auto opf = readXml(package->part);
        if (opf.localName() != "package") fail(invalid);
        const auto* manifest = opf.child("manifest");
        const auto* spine = opf.child("spine");
        if (!manifest || !spine) fail(invalid);
        manifestItems(*manifest, package->part);
        metadata(opf);
        if (const auto* guide = opf.child("guide")) coverGuide(*guide, package->part);
        tableOfContents(*spine);

        for (const auto& reference : spine->children) {
            checkStop(options_.stop);
            if (reference.localName() != "itemref") continue;
            if (++chapters_ > maxChapters) fail("error.documents.book_limit");
            const auto item = manifest_.find(books::attr(reference, "idref"));
            if (item == manifest_.end()) {
                document_.notice("notice.documents.epub_spine");
                continue;
            }
            if (!chapterPaths_.insert(item->second.path).second) {
                document_.notice("notice.documents.epub_spine");
                continue;
            }
            if (item->second.media != "application/xhtml+xml" && item->second.media != "text/html") {
                document_.notice("notice.documents.epub_spine");
                continue;
            }
            if (!entry(item->second.path)) {
                document_.notice("notice.documents.epub_spine");
                continue;
            }
            chapter(item->second.path);
        }
        if (!readChapters_) fail(invalid);
        targets_.finish(document_, options_.stop);
        return std::move(document_);
    }

private:
    const formats::ZipEntry* entry(std::string_view path) const {
        const auto* member = zip_.find(path);
        return member && !member->directory && !member->link ? member : nullptr;
    }

    formats::Bytes markup(std::string_view path) {
        checkStop(options_.stop);
        const auto* member = entry(path);
        if (!member) fail(invalid, path);
        const auto limit = std::min({options_.maxXmlBytes, maxMarkup, maxChapter});
        if (member->size > limit || member->size > maxMarkup - markupBytes_) fail("error.documents.book_limit");
        markupBytes_ += member->size;
        return need(zip_.read(*member, limit, options_.stop), invalid);
    }

    XmlNode readXml(std::string_view path) {
        return xml(markup(path), std::min(options_.maxXmlBytes, maxChapter), options_.stop, invalid);
    }

    HtmlNode html(std::string_view path) {
        const auto bytes = markup(path);
        const auto decoded = need(formats::decodeHtml(bytes), invalid);
        if (decoded.invalidSequences != 0) document_.notice("notice.documents.book_characters");
        std::size_t checked = 0;
        for (const char letter : decoded.utf8) {
            if (++checked % 4096 == 0) checkStop(options_.stop);
            if (letter == '<' && ++htmlTags_ > maxNodes) fail("error.documents.book_limit");
        }
        formats::HtmlParseOptions parse;
        parse.maxBytes = static_cast<std::size_t>(maxChapter);
        parse.maxDepth = maxDepth;
        parse.stop = options_.stop;
        return need(formats::parseHtml(decoded.utf8, parse), invalid);
    }

    void manifestItems(const XmlNode& manifest, std::string_view base) {
        for (const auto& node : manifest.children) {
            checkStop(options_.stop);
            if (node.localName() != "item") continue;
            if (manifest_.size() >= maxEntries) fail("error.documents.book_limit");
            const auto id = books::attr(node, "id");
            const auto target = resolve(base, books::href(node));
            if (id.empty() || id.size() > maxAddress || !target || !target->id.empty()) continue;
            auto [at, inserted] = manifest_.try_emplace(id, Item{target->part, books::attr(node, "media-type"), books::attr(node, "properties")});
            if (inserted) {
                if (word(at->second.properties, "cover-image")) coverPath_ = at->second.path;
                if (word(at->second.properties, "nav")) navPath_ = at->second.path;
            }
        }
    }

    void metadata(const XmlNode& package) {
        if (const auto* meta = package.child("metadata")) {
            for (const auto& node : meta->children) {
                checkStop(options_.stop);
                if (node.kind != XmlNode::Kind::Element) continue;
                const auto tag = node.localName();
                if (tag == "title" && document_.title.empty()) document_.title = compact(node.textContent());
                else if (tag == "language" && document_.language.empty()) document_.language = compact(node.textContent());
                else if (tag == "creator") {
                    const auto author = compact(node.textContent());
                    if (!author.empty()) document_.author += (document_.author.empty() ? "" : "; ") + author;
                } else if (tag == "meta" && books::attr(node, "name") == "cover") {
                    const auto item = manifest_.find(books::attr(node, "content"));
                    if (item != manifest_.end() && coverPath_.empty()) coverPath_ = item->second.path;
                } else if (tag != "identifier" && !(tag == "meta" && books::attr(node, "property") == "dcterms:modified")) {
                    document_.notice("notice.documents.book_metadata");
                }
            }
        }
        if (!coverPath_.empty()) {
            coverIndex_ = picture(coverPath_);
            if (coverIndex_) addCover(document_, *coverIndex_, document_.pictures[*coverIndex_].name);
        }
    }

    void coverGuide(const XmlNode& guide, std::string_view base) {
        for (const auto& item : guide.children) {
            if (item.localName() != "reference" || books::attr(item, "type") != "cover") continue;
            if (auto target = resolve(base, books::href(item))) {
                coverPage_ = std::move(target->part);
                if (!coverIndex_ && entry(coverPage_)) {
                    const auto page = html(coverPage_);
                    const auto* image = page.find("img");
                    if (image) {
                        auto address = resolve(coverPage_, imageUrl(*image));
                        if (address) coverIndex_ = picture(address->part);
                    }
                    if (coverIndex_) addCover(document_, *coverIndex_, image ? attr(*image, "alt") : std::string_view{});
                }
                return;
            }
        }
    }

    void label(std::string_view part, std::string_view url, std::string text, int level) {
        if (!text.empty()) if (auto target = resolve(part, url)) labels_.try_emplace(std::move(*target), Label{std::move(text), level});
    }

    void navList(const HtmlNode& node, std::string_view part, int level) {
        checkStop(options_.stop);
        if (node.is("a")) label(part, attr(node, "href"), compact(node.textContent()), level);
        else for (const auto& child : node.children) navList(child, part, node.is("li") && child.is("ol") ? std::min(level + 1, 6) : level);
    }

    bool navToc(const HtmlNode& node) {
        checkStop(options_.stop);
        if (node.is("nav") && (semantic(node, "toc") || attr(node, "role") == "doc-toc")) {
            navList(node, navPath_, 1);
            return true;
        }
        for (const auto& child : node.children) if (navToc(child)) return true;
        return false;
    }

    void ncxMap(const XmlNode& node, std::string_view part, int level) {
        checkStop(options_.stop);
        for (const auto& point : node.children) {
            if (point.localName() != "navPoint") continue;
            const auto* title = point.child("navLabel");
            const auto* content = point.child("content");
            if (title && content) label(part, books::attr(*content, "src"), compact(title->textContent()), level);
            ncxMap(point, part, std::min(level + 1, 6));
        }
    }

    void tableOfContents(const XmlNode& spine) {
        if (!navPath_.empty() && entry(navPath_)) navToc(html(navPath_));
        if (!labels_.empty()) return;
        const auto item = manifest_.find(books::attr(spine, "toc"));
        if (item != manifest_.end() && entry(item->second.path)) {
            const auto ncx = readXml(item->second.path);
            if (const auto* map = ncx.child("navMap")) ncxMap(*map, item->second.path, 1);
        }
    }

    std::optional<std::size_t> picture(std::string_view path) {
        auto [at, inserted] = loaded_.try_emplace(std::string(path));
        if (!inserted) return at->second;
        if (loaded_.size() > maxEntries) fail("error.documents.book_limit");
        const auto* member = entry(path);
        if (!member) document_.notice("notice.documents.broken_picture");
        else if (pictures_.permits(member->size)) {
            auto result = zip_.read(*member, std::min(options_.maxPictureBytes, maxPicture), options_.stop);
            if (result.cancelled()) checkStop(options_.stop);
            if (result) {
                const auto file = path.substr(path.rfind('/') + 1);
                at->second = pictures_.add(std::string(file), std::move(*result));
            } else document_.notice("notice.documents.broken_picture");
        }
        return at->second;
    }

    std::string link(std::string_view url) {
        if (webLink(url)) return std::string(url);
        if (auto target = resolve(part_, url); target && entry(target->part)) return targets_.link(*target);
        if (!url.empty()) document_.notice("notice.documents.book_link");
        return {};
    }

    std::optional<Address> address(const HtmlNode& node) const {
        const auto id = node.attribute("id").value_or(node.is("a") ? attr(node, "name") : std::string_view{});
        if (id.empty() || id.size() > maxAddress) return {};
        return Address{part_, std::string(id)};
    }

    void anchor(const HtmlNode& node, std::vector<Inline>& out) {
        if (auto id = address(node)) targets_.anchor(out, *id);
    }

    void inlinePicture(const HtmlNode& node, std::vector<Inline>& out, std::string_view url) {
        const auto source = imageUrl(node);
        const auto target = resolve(part_, source);
        auto image = makeInline(Inline::Kind::Image, attr(node, "alt"));
        if (!target) document_.notice("notice.documents.external_picture");
        else if (auto index = picture(target->part)) {
            if (omitCover_ && coverIndex_ == index && !skippedCover_) {
                if (!image.text.empty()) document_.blocks.front().content.back().text = image.text;
                skippedCover_ = true;
                return;
            }
            image.index = *index;
            image.link = url;
            out.push_back(std::move(image));
            return;
        }
        if (!image.text.empty()) out.push_back(makeInline(Inline::Kind::Text, image.text));
    }

    void inlines(const HtmlNode& node, std::vector<Inline>& out, TextStyle style = {}, std::string_view url = {}, bool pre = false) {
        checkStop(options_.stop);
        if (node.kind == HtmlNode::Kind::Text) {
            std::string text;
            if (pre) text = node.text;
            else for (const char letter : node.text) {
                const char normalized = letter == '\n' || letter == '\t' || letter == '\r' || letter == '\f' ? ' ' : letter;
                if (normalized != ' ' || !text.ends_with(' ')) text += normalized;
            }
            if (text.empty()) return;
            auto part = makeInline(Inline::Kind::Text, text);
            part.style = std::move(style);
            part.link = url;
            out.push_back(std::move(part));
            return;
        }
        if (node.kind != HtmlNode::Kind::Element || hidden(node)) return;
        anchor(node, out);
        const auto& tag = node.name;
        if (tag == "img") return inlinePicture(node, out, url);
        if (tag == "br") return addBreak(out);
        if (tag == "svg") {
            if (const auto* image = node.find("img")) inlinePicture(*image, out, url);
            else document_.notice("notice.documents.book_picture_type");
            return;
        }
        std::string target;
        if (tag == "a") {
            if (bookRole(node, "backlink") || attr(node, "role") == "doc-backlink") return;
            target = link(attr(node, "href"));
            url = target;
            if ((bookRole(node, "noteref") || attr(node, "role") == "doc-noteref") && target.starts_with('#')) {
                auto part = makeInline(Inline::Kind::Note, compact(node.textContent()));
                part.link = target;
                out.push_back(std::move(part));
                return;
            }
        }
        if (tag == "b" || tag == "strong") style.bold = true;
        if (tag == "i" || tag == "em") style.italic = true;
        if (tag == "s" || tag == "strike" || tag == "del") style.strike = true;
        if (tag == "u") style.underline = true;
        if (tag == "code" || tag == "kbd" || tag == "samp") style.code = true;
        if (tag == "sup") style.script = Script::Superscript;
        if (tag == "sub") style.script = Script::Subscript;
        for (const auto& child : node.children) inlines(child, out, style, url, pre);
    }

    bool tocHeading(const Address& target, std::vector<Block>& out, int quote, const HtmlNode* existing) {
        const auto found = labels_.find(target);
        if (found == labels_.end() || !usedLabels_.insert(target).second) return false;
        if (existing && compact(existing->textContent()) == found->second.text) return false;
        Block block;
        block.kind = Block::Kind::Heading;
        block.quote = quote;
        block.level = found->second.level;
        targets_.anchor(block.content, target);
        block.content.push_back(makeInline(Inline::Kind::Text, found->second.text));
        out.push_back(std::move(block));
        return true;
    }

    void poemLines(const HtmlNode& node, std::vector<Inline>& content) {
        bool line = false, stanza = false;
        for (const auto& child : node.children) {
            checkStop(options_.stop);
            if (hidden(child) || (child.kind == HtmlNode::Kind::Text && blank(child.text) && child.text.find('\n') != child.text.npos)) continue;
            if (bookRole(child, "stanza")) {
                if (line || stanza) {
                    addBreak(content);
                    addBreak(content);
                }
                anchor(child, content);
                poemLines(child, content);
                line = false;
                stanza = true;
            } else {
                const bool separate = child.is("p") || child.is("div") || bookRole(child, "line");
                if (stanza || (separate && line)) addBreak(content);
                inlines(child, content);
                line = !child.is("br");
                stanza = false;
            }
        }
    }

    void tableRows(const HtmlNode& node, Block& block, bool header) {
        for (const auto& child : node.children) {
            checkStop(options_.stop);
            if (child.is("tbody") || child.is("thead") || child.is("tfoot")) tableRows(child, block, child.is("thead"));
            if (!child.is("tr")) continue;
            Row row;
            row.header = true;
            for (const auto& td : child.children) {
                if (!td.is("th") && !td.is("td")) continue;
                row.header = row.header && td.is("th");
                Cell cell;
                cell.columns = span(attr(td, "colspan"));
                cell.rows = span(attr(td, "rowspan"));
                flow(td, cell.blocks, 0, 0);
                row.cells.push_back(std::move(cell));
            }
            if (!row.cells.empty()) {
                row.header = row.header || header;
                block.rows.push_back(std::move(row));
            }
        }
    }

    void list(const HtmlNode& node, std::vector<Block>& out, int quote, int level) {
        const auto id = ++lists_;
        int number = span(attr(node, "start"));
        for (const auto& child : node.children) {
            checkStop(options_.stop);
            if (!child.is("li")) continue;
            const auto start = out.size();
            flow(child, out, quote, level + 1);
            if (start == out.size()) out.emplace_back();
            if (!out[start].item) out[start].item = ListItem{level, node.is("ol"), number,
                node.is("ol") ? std::to_string(number) + "." : "-", id};
            ++number;
        }
    }

    void readNote(const HtmlNode& node) {
        const auto id = address(node);
        if (!id || !notes_.insert(*id).second) return;
        targets_.note(*id, document_.notes.size());
        const auto index = document_.notes.size();
        document_.notes.emplace_back();
        std::vector<Block> blocks;
        flow(node, blocks, 0, 0);
        document_.notes[index] = std::move(blocks);
    }

    void flow(const HtmlNode& parent, std::vector<Block>& out, int quote, int level, bool root = false) {
        Block paragraph;
        paragraph.quote = quote;
        auto flush = [&] {
            if (paragraph.content.empty()) return;
            out.push_back(std::move(paragraph));
            paragraph = Block{};
            paragraph.quote = quote;
        };
        if (root) targets_.anchor(paragraph.content, {part_, {}});
        anchor(parent, paragraph.content);
        for (const auto& node : parent.children) {
            checkStop(options_.stop);
            if (hidden(node)) continue;
            if (node.kind == HtmlNode::Kind::Text && blank(node.text) && (paragraph.content.empty())) continue;
            if (auto id = address(node); id && labels_.find(*id) != labels_.end() && !noteNode(node)) {
                flush();
                tocHeading(*id, out, quote, heading(node) ? &node : firstHeading(node));
            }
            if (noteNode(node)) readNote(node);
            else if (word(attr(node, "class"), "poem") || semantic(node, "poem")) {
                flush();
                Block block;
                block.kind = Block::Kind::Code;
                block.quote = quote;
                anchor(node, block.content);
                poemLines(node, block.content);
                out.push_back(std::move(block));
            } else if (container(node)) {
                flush();
                flow(node, out, quote + (node.is("blockquote") ? 1 : 0), level);
            } else if (node.is("ol") || node.is("ul")) {
                anchor(node, paragraph.content);
                flush();
                list(node, out, quote, level);
            } else if (node.is("table") || node.is("hr") || node.is("p") || node.is("pre") || node.is("figcaption")
                || node.is("dt") || heading(node)) {
                flush();
                Block block;
                block.quote = quote;
                if (node.is("table")) {
                    block.kind = Block::Kind::Table;
                    anchor(node, block.content);
                    if (const auto* caption = node.find("caption")) {
                        Block labelBlock;
                        labelBlock.quote = quote;
                        inlines(*caption, labelBlock.content);
                        out.push_back(std::move(labelBlock));
                    }
                    tableRows(node, block, false);
                } else if (node.is("hr")) {
                    block.kind = Block::Kind::Rule;
                    anchor(node, block.content);
                } else {
                    if (const auto depth = heading(node)) {
                        block.kind = Block::Kind::Heading;
                        block.level = depth;
                    } else if (node.is("pre")) block.kind = Block::Kind::Code;
                    inlines(node, block.content, {}, {}, node.is("pre"));
                }
                out.push_back(std::move(block));
            } else inlines(node, paragraph.content);
        }
        flush();
    }

    void chapter(const std::string& part) {
        const auto tree = html(part);
        const auto* body = tree.find("body");
        if (!body) fail(invalid, part);
        part_ = part;
        ++readChapters_;
        omitCover_ = part == coverPage_ || (readChapters_ == 1 && coverIndex_ && blank(body->textContent()));
        skippedCover_ = false;
        tocHeading({part, {}}, document_.blocks, 0, firstHeading(*body));
        flow(*body, document_.blocks, 0, 0, true);
    }

    formats::ZipReader zip_;
    const ReadOptions& options_;
    Document document_;
    Pictures pictures_;
    Targets targets_;
    std::map<std::string_view, Item, std::less<>> manifest_;
    std::map<std::string, std::optional<std::size_t>, std::less<>> loaded_;
    std::map<Address, Label> labels_;
    std::set<Address> usedLabels_, notes_;
    std::set<std::string, std::less<>> chapterPaths_;
    std::string part_, coverPath_, coverPage_, navPath_;
    std::optional<std::size_t> coverIndex_;
    std::uint64_t markupBytes_ = 0;
    std::size_t htmlTags_ = 0, chapters_ = 0, readChapters_ = 0;
    std::uint32_t lists_ = 0;
    bool omitCover_ = false, skippedCover_ = false;
};

}

Result<Document> readEpub(const std::filesystem::path& path, const ReadOptions& options) {
    return books::guarded([&] { return EpubReader(archive(path, invalid, options.stop), options).read(); });
}

}
