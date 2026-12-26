#include "books_detail.h"

#include <windows.h>
#include <objbase.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <format>

namespace mt::documents {
namespace {

using namespace books;

constexpr std::string_view fbNamespace = "http://www.gribuser.ru/xml/fictionbook/2.0";
constexpr std::string_view opfNamespace = "http://www.idpf.org/2007/opf";
constexpr std::string_view xhtmlNamespace = "http://www.w3.org/1999/xhtml";
constexpr std::string_view epubNamespace = "http://www.idpf.org/2007/ops";
constexpr std::string_view ncxNamespace = "http://www.daisy.org/z3986/2005/ncx/";
constexpr std::string_view dcNamespace = "http://purl.org/dc/elements/1.1/";
constexpr std::string_view containerNamespace = "urn:oasis:names:tc:opendocument:xmlns:container";

std::string id(std::string_view prefix, std::size_t index) {
    return std::string(prefix) + std::to_string(index + 1);
}

std::string uuid() {
    GUID guid{};
    std::array<wchar_t, 40> text{};
    if (FAILED(CoCreateGuid(&guid)) || !StringFromGUID2(guid, text.data(), static_cast<int>(text.size()))) fail("error.documents.book_io");
    std::string value = "urn:uuid:";
    for (std::size_t at = 1; at <= 36; ++at) value += static_cast<char>(text[at]);
    return value;
}

std::string_view language(const Document& document) {
    return document.language.empty() ? "und" : std::string_view(document.language);
}

std::string_view title(const Document& document) {
    return document.title.empty() ? "Untitled" : std::string_view(document.title);
}

std::string chapterFile(std::size_t index) {
    return id("chapter-", index) + ".xhtml";
}

bool topHeading(const Block& block) {
    return block.kind == Block::Kind::Heading && block.quote == 0;
}

bool onlyAnchors(const Block& block) {
    return block.kind == Block::Kind::Paragraph && !block.item && std::ranges::all_of(block.content, [](const Inline& part) {
        return part.kind == Inline::Kind::Anchor || (part.kind == Inline::Kind::Text && blank(part.text));
    });
}

bool poem(const Block& block) {
    return block.kind == Block::Kind::Code && std::ranges::none_of(block.content, [](const Inline& part) { return part.style.code; });
}

class CappedSink final : public formats::ByteSink {
public:
    CappedSink(formats::ByteSink& sink, std::uint64_t limit, std::stop_token stop) : sink_(sink), remaining_(limit), stop_(stop) {}

    formats::Status write(formats::ByteView bytes) override {
        if (stop_.stop_requested()) return Error{std::string(formats::cancelledKey), {}};
        if (bytes.size() > remaining_) return Error{"error.documents.book_limit", {}};
        remaining_ -= bytes.size();
        return sink_.write(bytes);
    }

private:
    formats::ByteSink& sink_;
    std::uint64_t remaining_;
    std::stop_token stop_;
};

void base64(XmlWriter& writer, formats::ByteView bytes, std::stop_token stop) {
    constexpr std::string_view alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string line;
    line.reserve(4096);
    for (std::size_t at = 0; at < bytes.size(); at += 3) {
        const unsigned a = bytes[at];
        const unsigned b = at + 1 < bytes.size() ? bytes[at + 1] : 0;
        const unsigned c = at + 2 < bytes.size() ? bytes[at + 2] : 0;
        line += alphabet[a >> 2];
        line += alphabet[((a & 3) << 4) | (b >> 4)];
        line += at + 1 < bytes.size() ? alphabet[((b & 15) << 2) | (c >> 6)] : '=';
        line += at + 2 < bytes.size() ? alphabet[c & 63] : '=';
        if (line.size() == 4096) {
            checkStop(stop);
            writer.text(line);
            line.clear();
        }
    }
    writer.text(line);
}

struct Asset {
    std::string name, type;
};

struct Destination {
    std::string id;
    std::size_t file;
};

struct Toc {
    std::string label, target;
    int level;
};

struct Chapter {
    std::size_t begin, end;
    std::string title;
};

class Export {
public:
    Export(Document document, std::stop_token stop, bool epub) : document_(std::move(document)), stop_(stop), epub_(epub) {}

    Converted write(const std::filesystem::path& path) {
        prepare();
        const auto file = need(formats::OutputFile::create(path));
        if (epub_) epub(*file);
        else {
            CappedSink sink(*file, maxMarkup, stop_);
            XmlWriter writer(sink);
            fb2(writer);
            finish(writer);
        }
        checkStop(stop_);
        auto output = need(file->commit());
        return {std::move(output), std::move(document_.notices)};
    }

private:
    void layout() { document_.notice("notice.documents.book_layout"); }

    void account(std::size_t size = 0) {
        checkStop(stop_);
        if (++nodes_ > maxNodes || size > maxMarkup - textSize_) fail("error.documents.book_limit");
        textSize_ += size;
    }

    void prepare() {
        account(document_.title.size());
        account(document_.author.size());
        account(document_.language.size());
        if (document_.blocks.size() > maxNodes || document_.notes.size() > maxNodes || document_.pictures.size() > maxPictures) fail("error.documents.book_limit");
        if (!document_.header.empty() || !document_.footer.empty() || !document_.firstHeader.empty() || !document_.firstFooter.empty()) layout();
        preparePictures();
        cover_ = cover(document_);
        begin_ = cover_ ? 1 : 0;
        if (cover_ && assets_[*cover_].name.empty()) cover_.reset();
        if (epub_) prepareChapters();
        else {
            chapters_.push_back({begin_, document_.blocks.size(), {}});
            scan(mainBlocks(), 0);
        }
        for (const auto& note : document_.notes) {
            account();
            scan(note, chapters_.size());
        }
    }

    void preparePictures() {
        std::uint64_t total = 0;
        assets_.resize(document_.pictures.size());
        for (std::size_t at = 0; at < document_.pictures.size(); ++at) {
            checkStop(stop_);
            const auto& bytes = document_.pictures[at].bytes;
            if (bytes.size() > maxPicture || bytes.size() > maxPictureTotal - total) fail("error.documents.book_limit");
            total += bytes.size();
            auto type = rasterType(bytes);
            if (type.empty()) document_.notice("notice.documents.book_picture_type");
            else assets_[at] = {id(epub_ ? "images/picture-" : "picture-", at) + "." + std::string(pictureExtension(type)), std::move(type)};
        }
        if (!epub_ && total > maxMarkup / 4 * 3) fail("error.documents.book_limit");
    }

    void scan(std::span<const Block> blocks, std::size_t file, std::size_t depth = 0) {
        if (depth > 12) fail("error.documents.book_limit");
        for (const auto& block : blocks) {
            account();
            const Inline* cellAnchor = nullptr;
            for (const auto& part : block.content) {
                account(part.text.size());
                account(part.link.size());
                if (part.kind != Inline::Kind::Anchor || part.text.empty()) continue;
                auto [at, inserted] = anchors_.try_emplace(part.text, Destination{id("a-", anchors_.size()), file});
                if (!inserted) continue;
                if (!epub_ && depth != 0 && cellAnchor) {
                    at->second = anchors_.at(cellAnchor->text);
                    continue;
                }
                cellAnchor = &part;
                locations_.try_emplace(&part, &at->second);
            }
            for (const auto& row : block.rows) {
                account();
                for (const auto& cell : row.cells) {
                    account();
                    scan(cell.blocks, file, depth + 1);
                }
            }
        }
    }

    std::span<const Block> mainBlocks() const {
        return std::span(document_.blocks).subspan(begin_);
    }

    void addChapter(std::size_t from, std::size_t to) {
        const auto auxiliary = static_cast<std::size_t>(cover_.has_value()) + static_cast<std::size_t>(!document_.notes.empty());
        if (chapters_.size() + auxiliary >= maxChapters) fail("error.documents.book_limit");
        chapters_.push_back({from, to, {}});
    }

    void prepareChapters() {
        const auto& blocks = document_.blocks;
        int top = 6;
        for (const auto& block : mainBlocks()) {
            checkStop(stop_);
            if (topHeading(block)) top = std::min(top, std::clamp(block.level, 1, 6));
        }
        std::size_t start = begin_, afterText = begin_;
        for (std::size_t at = begin_; at < blocks.size(); ++at) {
            checkStop(stop_);
            if (topHeading(blocks[at]) && std::clamp(blocks[at].level, 1, 6) == top && afterText > start) {
                addChapter(start, afterText);
                start = afterText;
            }
            if (!onlyAnchors(blocks[at])) afterText = at + 1;
        }
        addChapter(start, blocks.size());
        for (std::size_t i = 0; i < chapters_.size(); ++i) {
            auto& chapter = chapters_[i];
            const auto page = chapterFile(i);
            const auto contents = std::span(blocks).subspan(chapter.begin, chapter.end - chapter.begin);
            scan(contents, i);
            std::vector<Toc> headings;
            std::size_t index = chapter.begin;
            for (const auto& block : contents) {
                checkStop(stop_);
                if (topHeading(block)) {
                    auto name = compact(plainText(block.content));
                    if (!name.empty()) headings.push_back({std::move(name), page + "#" + id("heading-", index), std::clamp(block.level, 1, 6) - top});
                }
                ++index;
            }
            chapter.title = headings.empty() ? std::string(title(document_)) : headings.front().label;
            const bool startsWithHeading = !headings.empty() && headings.front().level == 0;
            if (!startsWithHeading) toc_.push_back({chapter.title, page, 0});
            for (auto& item : headings) {
                item.level = std::max(item.level, startsWithHeading ? 0 : 1);
                toc_.push_back(std::move(item));
            }
        }
    }

    void finish(XmlWriter& writer) {
        const auto result = writer.finish();
        if (!result && result.error().key == "error.documents.book_limit") throw Failure{result.error()};
        need(result);
        if (writer.replacedCharacters()) document_.notice("notice.documents.book_characters");
    }

    std::string filename(std::size_t file) const {
        return file == chapters_.size() ? "notes.xhtml" : chapterFile(file);
    }

    std::string link(std::string_view value) {
        if (value.empty()) return {};
        if (value.starts_with('#')) {
            const auto found = anchors_.find(value.substr(1));
            if (found != anchors_.end()) {
                const auto& dest = found->second;
                return (epub_ && dest.file != current_ ? filename(dest.file) : "") + "#" + dest.id;
            }
        } else if (webLink(value)) return std::string(value);
        document_.notice("notice.documents.book_link");
        return {};
    }

    const Destination* location(const Inline& part) const {
        const auto found = locations_.find(&part);
        return found == locations_.end() ? nullptr : found->second;
    }

    void emitAnchor(XmlWriter& writer, const Inline& part, std::string_view tag) {
        if (const auto* dest = location(part)) {
            writer.start(tag).attribute("id", dest->id);
            if (epub_) writer.start("wbr").end();
            writer.end();
        }
    }

    void fbAnchors(XmlWriter& writer, const Block& block) {
        for (const auto& part : block.content) if (part.kind == Inline::Kind::Anchor) emitAnchor(writer, part, "p");
    }

    void image(XmlWriter& writer, const Inline& part) {
        if (part.index >= assets_.size() || assets_[part.index].name.empty()) {
            document_.notice("notice.documents.book_picture_type");
            writer.text(part.text);
            return;
        }
        const auto& asset = assets_[part.index];
        writer.start(epub_ ? "img" : "image");
        writer.attribute(epub_ ? "src" : "l:href", epub_ ? asset.name : "#" + asset.name);
        if (epub_ || !part.text.empty()) writer.attribute("alt", part.text);
        writer.end();
    }

    void inlinePart(XmlWriter& writer, const Inline& part, std::string_view text) {
        checkStop(stop_);
        if (part.kind == Inline::Kind::Anchor) {
            if (epub_) emitAnchor(writer, part, "span");
            return;
        }
        if (part.kind == Inline::Kind::LineBreak) {
            if (epub_) writer.start("br").end();
            else writer.text(" ");
            return;
        }
        if (part.kind == Inline::Kind::Note) {
            if (part.index >= document_.notes.size()) {
                document_.notice("notice.documents.book_note");
                writer.text(text);
                return;
            }
            const auto url = (epub_ && current_ != chapters_.size() ? "notes.xhtml#" : "#") + id("note-", part.index);
            writer.start("a").attribute(epub_ ? "href" : "l:href", url);
            writer.attribute(epub_ ? "epub:type" : "type", epub_ ? "noteref" : "note").text(text.empty() ? std::to_string(part.index + 1) : std::string(text)).end();
            return;
        }
        const auto url = link(part.link);
        if (!url.empty()) writer.start("a").attribute(epub_ ? "href" : "l:href", url);
        if (part.kind == Inline::Kind::Image) image(writer, part);
        else {
            const auto& style = part.style;
            std::array<std::string_view, 6> tags{};
            std::size_t count = 0;
            if (style.bold) tags[count++] = "strong";
            if (style.italic) tags[count++] = epub_ ? "em" : "emphasis";
            if (style.strike) tags[count++] = epub_ ? "s" : "strikethrough";
            if (style.underline && epub_) tags[count++] = "u";
            if (style.code) tags[count++] = "code";
            if (style.script != Script::None) tags[count++] = style.script == Script::Superscript ? "sup" : "sub";
            if (style.color || style.background || style.sizePt != 0 || !style.font.empty() || style.smallCaps || (!epub_ && style.underline)
                || (part.kind != Inline::Kind::Text)) layout();
            for (std::size_t at = 0; at < count; ++at) writer.start(tags[at]);
            writer.text(text);
            while (count != 0) {
                writer.end();
                --count;
            }
        }
        if (!url.empty()) writer.end();
    }

    void content(XmlWriter& writer, const Block& block) {
        for (const auto& part : block.content) inlinePart(writer, part, part.text);
    }

    void lines(XmlWriter& writer, const Block& block, std::string_view tag, bool stanza) {
        bool openLine = false, openStanza = false, written = false;
        unsigned breaks = 0;
        auto startLine = [&] {
            if (openLine) return;
            if (stanza && openStanza && breaks > 1) {
                writer.end();
                openStanza = false;
            }
            if (stanza && !openStanza) {
                writer.start("stanza");
                openStanza = true;
            }
            writer.start(tag);
            openLine = true;
            written = true;
            breaks = 0;
        };
        auto lineBreak = [&] {
            if (openLine) {
                writer.end();
                openLine = false;
            }
            ++breaks;
        };
        for (const auto& part : block.content) {
            checkStop(stop_);
            if (part.kind == Inline::Kind::LineBreak) lineBreak();
            else if (part.kind == Inline::Kind::Text && part.text.find('\n') != part.text.npos) {
                std::string_view remaining(part.text);
                while (!remaining.empty()) {
                    const auto end = remaining.find('\n');
                    if (end != 0) {
                        startLine();
                        inlinePart(writer, part, remaining.substr(0, end));
                    }
                    if (end == remaining.npos) break;
                    lineBreak();
                    remaining.remove_prefix(end + 1);
                }
            } else if (part.kind != Inline::Kind::Anchor && (part.kind != Inline::Kind::Text || !part.text.empty())) {
                startLine();
                inlinePart(writer, part, part.text);
            }
        }
        if (!written) startLine();
        if (openLine) writer.end();
        if (openStanza) writer.end();
    }

    void fbCell(XmlWriter& writer, std::span<const Block> blocks) {
        bool first = true;
        for (const auto& block : blocks) {
            if (!first) writer.text(" ");
            first = false;
            if (block.kind == Block::Kind::Table) {
                for (const auto& row : block.rows) for (const auto& cell : row.cells) {
                    writer.text(" ");
                    fbCell(writer, cell.blocks);
                }
                layout();
            } else content(writer, block);
        }
    }

    const Destination* cellId(const Cell& cell) const {
        for (const auto& block : cell.blocks) for (const auto& part : block.content) {
            if (const auto* found = location(part)) return found;
        }
        return nullptr;
    }

    void table(XmlWriter& writer, const Block& block) {
        writer.start("table");
        for (const auto& row : block.rows) {
            checkStop(stop_);
            writer.start("tr");
            for (const auto& cell : row.cells) {
                writer.start(row.header ? "th" : "td");
                if (cell.columns > 1) writer.attribute("colspan", std::to_string(std::min(cell.columns, 1000)));
                if (cell.rows > 1) writer.attribute("rowspan", std::to_string(std::min(cell.rows, 1000)));
                if (epub_) epubBlocks(writer, cell.blocks);
                else {
                    if (const auto* anchor = cellId(cell)) writer.attribute("id", anchor->id);
                    fbCell(writer, cell.blocks);
                }
                writer.end();
            }
            writer.end();
        }
        writer.end();
    }

    void fbBlocks(XmlWriter& writer, std::span<const Block> blocks) {
        bool quoted = false;
        for (const auto& block : blocks) {
            checkStop(stop_);
            if (quoted && block.quote == 0) {
                writer.end();
                quoted = false;
            }
            if (!quoted && block.quote > 0) {
                writer.start("cite");
                quoted = true;
            }
            if (block.quote > 1 || block.item || block.kind == Block::Kind::Rule) layout();
            fbAnchors(writer, block);
            if (onlyAnchors(block) && !block.content.empty()) continue;
            if (block.kind == Block::Kind::Table) table(writer, block);
            else if (block.kind == Block::Kind::Rule || block.content.empty()) writer.start("empty-line").end();
            else if (poem(block)) {
                writer.start("poem");
                lines(writer, block, "v", true);
                writer.end();
            } else if (block.item) {
                writer.start("p").text(block.item->marker).text(" ");
                content(writer, block);
                writer.end();
            } else lines(writer, block, block.kind == Block::Kind::Heading ? "subtitle" : "p", false);
        }
        if (quoted) writer.end();
    }

    void fbSections(XmlWriter& writer, std::span<const Block> blocks, std::size_t& at, int parent) {
        const auto start = at;
        while (at < blocks.size() && !topHeading(blocks[at])) ++at;
        const bool children = at < blocks.size() && std::clamp(blocks[at].level, 1, 6) > parent;
        if (at != start) {
            if (children || parent == 0) writer.start("section");
            fbBlocks(writer, blocks.subspan(start, at - start));
            if (children || parent == 0) writer.end();
        }
        while (at < blocks.size()) {
            checkStop(stop_);
            const auto& block = blocks[at];
            const int level = std::clamp(block.level, 1, 6);
            if (level <= parent) break;
            writer.start("section").start("title");
            lines(writer, block, "p", false);
            writer.end();
            const auto contentStart = ++at;
            while (at < blocks.size() && !topHeading(blocks[at])) ++at;
            const bool nested = at < blocks.size() && std::clamp(blocks[at].level, 1, 6) > level;
            if (nested) writer.start("section");
            fbAnchors(writer, block);
            fbBlocks(writer, blocks.subspan(contentStart, at - contentStart));
            if (nested) {
                writer.end();
                fbSections(writer, blocks, at, level);
            }
            writer.end();
        }
    }

    void fb2(XmlWriter& writer) {
        writer.start("FictionBook").attribute("xmlns", fbNamespace).attribute("xmlns:l", xlink);
        writer.start("description").start("title-info").element("genre", "unrecognised");
        writer.start("author").element("nickname", document_.author).end().element("book-title", title(document_));
        if (cover_) writer.start("coverpage").start("image").attribute("l:href", "#" + assets_[*cover_].name)
            .attribute("alt", document_.blocks.front().content[1].text).end().end();
        writer.element("lang", language(document_)).end();
        writer.start("document-info").start("author").element("nickname", document_.author).end();
        writer.element("date", std::format("{:%Y-%m-%d}", std::chrono::floor<std::chrono::days>(std::chrono::system_clock::now())));
        writer.element("id", uuid()).element("version", "1.0").end().end();
        writer.start("body");
        std::size_t at = 0;
        if (mainBlocks().empty()) writer.start("section").start("empty-line").end().end();
        else fbSections(writer, mainBlocks(), at, 0);
        writer.end();
        if (!document_.notes.empty()) {
            writer.start("body").attribute("name", "notes");
            for (std::size_t index = 0; index < document_.notes.size(); ++index) {
                writer.start("section").attribute("id", id("note-", index));
                if (document_.notes[index].empty()) writer.start("empty-line").end();
                else fbBlocks(writer, document_.notes[index]);
                writer.end();
            }
            writer.end();
        }
        for (std::size_t index = 0; index < assets_.size(); ++index) {
            const auto& asset = assets_[index];
            if (asset.name.empty()) continue;
            writer.start("binary").attribute("id", asset.name).attribute("content-type", asset.type);
            base64(writer, document_.pictures[index].bytes, stop_);
            writer.end();
        }
        writer.end();
    }

    void xhtml(XmlWriter& writer, std::string_view name) {
        writer.start("html").attribute("xmlns", xhtmlNamespace).attribute("xmlns:epub", epubNamespace)
            .attribute("lang", language(document_)).attribute("xml:lang", language(document_));
        writer.start("head").element("title", name).end().start("body");
    }

    void epubBlocks(XmlWriter& writer, std::span<const Block> blocks, std::optional<std::size_t> headingStart = {}) {
        int quote = 0;
        struct OpenList {
            std::uint32_t list;
            bool ordered;
            int level;
        };
        std::vector<OpenList> lists;
        const auto closeList = [&] {
            writer.end().end();
            lists.pop_back();
        };
        for (const auto& block : blocks) {
            checkStop(stop_);
            const int depth = std::clamp(block.quote, 0, 12);
            const bool inList = block.item && block.kind == Block::Kind::Paragraph && depth == quote;
            while (!lists.empty() && (!inList || lists.back().level > block.item->level
                || (lists.back().level == block.item->level && (lists.back().ordered != block.item->ordered || lists.back().list != block.item->list)))) closeList();
            while (quote < depth) {
                writer.start("blockquote");
                ++quote;
            }
            while (quote > depth) {
                writer.end();
                --quote;
            }
            if (block.item && block.kind == Block::Kind::Paragraph) {
                if (!lists.empty() && lists.back().level == block.item->level) writer.end();
                else {
                    lists.push_back({block.item->list, block.item->ordered, block.item->level});
                    writer.start(block.item->ordered ? "ol" : "ul");
                    if (block.item->ordered && block.item->number != 1) writer.attribute("start", std::to_string(block.item->number));
                }
                writer.start("li");
                content(writer, block);
            } else if (block.kind == Block::Kind::Table) {
                for (const auto& part : block.content) if (part.kind == Inline::Kind::Anchor) emitAnchor(writer, part, "span");
                table(writer, block);
            } else if (block.kind == Block::Kind::Rule) {
                for (const auto& part : block.content) if (part.kind == Inline::Kind::Anchor) emitAnchor(writer, part, "span");
                writer.start("hr").end();
            } else if (poem(block)) {
                writer.start("div").attribute("class", "poem");
                content(writer, block);
                writer.end();
            } else {
                const auto tag = block.kind == Block::Kind::Heading ? "h" + std::to_string(std::clamp(block.level, 1, 6))
                    : block.kind == Block::Kind::Code ? "pre" : "p";
                writer.start(tag);
                if (headingStart && topHeading(block)) writer.attribute("id", id("heading-", *headingStart));
                if (block.kind != Block::Kind::Code && block.content.empty()) writer.start("br").end();
                content(writer, block);
                writer.end();
            }
            if (headingStart) ++*headingStart;
        }
        while (!lists.empty()) closeList();
        while (quote > 0) {
            writer.end();
            --quote;
        }
    }

    void manifestItem(XmlWriter& writer, std::string_view identifier, std::string_view file, std::string_view media, std::string_view properties = {}) {
        writer.start("item").attribute("id", identifier).attribute("href", file).attribute("media-type", media);
        if (!properties.empty()) writer.attribute("properties", properties);
        writer.end();
    }

    void package(XmlWriter& writer, std::string_view identifier) {
        writer.start("package").attribute("xmlns", opfNamespace).attribute("version", "3.0").attribute("unique-identifier", "book-id");
        writer.start("metadata").attribute("xmlns:dc", dcNamespace);
        writer.start("dc:identifier").attribute("id", "book-id").text(identifier).end();
        writer.element("dc:title", title(document_)).element("dc:language", language(document_));
        if (!document_.author.empty()) writer.element("dc:creator", document_.author);
        writer.start("meta").attribute("property", "dcterms:modified")
            .text(std::format("{:%Y-%m-%dT%H:%M:%SZ}", std::chrono::floor<std::chrono::seconds>(std::chrono::system_clock::now()))).end();
        writer.end().start("manifest");
        manifestItem(writer, "nav", "nav.xhtml", "application/xhtml+xml", "nav");
        manifestItem(writer, "ncx", "toc.ncx", "application/x-dtbncx+xml");
        if (cover_) manifestItem(writer, "cover", "cover.xhtml", "application/xhtml+xml");
        for (std::size_t index = 0; index < chapters_.size(); ++index) manifestItem(writer, id("c-", index), chapterFile(index), "application/xhtml+xml");
        if (!document_.notes.empty()) manifestItem(writer, "notes", "notes.xhtml", "application/xhtml+xml");
        for (std::size_t index = 0; index < assets_.size(); ++index) {
            checkStop(stop_);
            const auto& asset = assets_[index];
            if (!asset.name.empty()) manifestItem(writer, id("p-", index), asset.name, asset.type, cover_ == index ? "cover-image" : "");
        }
        writer.end().start("spine").attribute("toc", "ncx");
        if (cover_) writer.start("itemref").attribute("idref", "cover").end();
        for (std::size_t index = 0; index < chapters_.size(); ++index) writer.start("itemref").attribute("idref", id("c-", index)).end();
        if (!document_.notes.empty()) writer.start("itemref").attribute("idref", "notes").attribute("linear", "no").end();
        writer.end();
        if (cover_) writer.start("guide").start("reference").attribute("type", "cover").attribute("href", "cover.xhtml").end().end();
        writer.end();
    }

    void tocItems(XmlWriter& writer, std::size_t& index, int level, bool ncx) {
        if (!ncx) writer.start("ol");
        while (index < toc_.size() && toc_[index].level > level) {
            checkStop(stop_);
            const auto& item = toc_[index];
            if (ncx) {
                writer.start("navPoint").attribute("id", id("toc-", index)).attribute("playOrder", std::to_string(index + 1));
                writer.start("navLabel").element("text", item.label).end();
                writer.start("content").attribute("src", item.target).end();
            } else writer.start("li").start("a").attribute("href", item.target).text(item.label).end();
            ++index;
            if (index < toc_.size() && toc_[index].level > item.level) tocItems(writer, index, item.level, ncx);
            writer.end();
        }
        if (!ncx) writer.end();
    }

    void nav(XmlWriter& writer) {
        xhtml(writer, title(document_));
        writer.start("nav").attribute("epub:type", "toc").attribute("id", "toc").element("h1", title(document_));
        std::size_t index = 0;
        tocItems(writer, index, -1, false);
        writer.end();
        if (cover_) writer.start("nav").attribute("epub:type", "landmarks").start("ol").start("li")
            .start("a").attribute("epub:type", "cover").attribute("href", "cover.xhtml").text("Cover").end().end().end().end();
        writer.end().end();
    }

    void ncx(XmlWriter& writer, std::string_view identifier) {
        writer.start("ncx").attribute("xmlns", ncxNamespace).attribute("version", "2005-1").start("head");
        const auto deepest = std::ranges::max_element(toc_, {}, &Toc::level);
        const auto depth = deepest == toc_.end() ? 1 : deepest->level + 1;
        writer.start("meta").attribute("name", "dtb:uid").attribute("content", identifier).end();
        writer.start("meta").attribute("name", "dtb:depth").attribute("content", std::to_string(depth)).end();
        writer.start("meta").attribute("name", "dtb:totalPageCount").attribute("content", "0").end();
        writer.start("meta").attribute("name", "dtb:maxPageNumber").attribute("content", "0").end();
        writer.end().start("docTitle").element("text", title(document_)).end().start("navMap");
        std::size_t index = 0;
        tocItems(writer, index, -1, true);
        writer.end().end();
    }

    template<class F>
    void zipXml(formats::ZipWriter& zip, std::string_view name, F write) {
        formats::MemorySink memory(maxChapter);
        CappedSink sink(memory, maxChapter, stop_);
        XmlWriter writer(sink);
        write(writer);
        finish(writer);
        if (memory.bytes().size() > maxMarkup - outputMarkup_) fail("error.documents.book_limit");
        outputMarkup_ += memory.bytes().size();
        formats::ZipAddOptions options;
        options.stop = stop_;
        need(zip.add(name, memory.bytes(), options));
    }

    void epub(formats::SeekableSink& file) {
        formats::ZipWriter zip(file);
        formats::ZipAddOptions stored;
        stored.method = formats::ZipMethod::Stored;
        stored.stop = stop_;
        need(zip.add("mimetype", formats::asBytes("application/epub+zip"), stored));
        zipXml(zip, "META-INF/container.xml", [&](XmlWriter& writer) {
            writer.start("container").attribute("xmlns", containerNamespace).attribute("version", "1.0");
            writer.start("rootfiles").start("rootfile").attribute("full-path", "EPUB/package.opf")
                .attribute("media-type", "application/oebps-package+xml").end().end().end();
        });
        const auto identifier = uuid();
        zipXml(zip, "EPUB/package.opf", [&](XmlWriter& writer) { package(writer, identifier); });
        zipXml(zip, "EPUB/nav.xhtml", [&](XmlWriter& writer) { nav(writer); });
        zipXml(zip, "EPUB/toc.ncx", [&](XmlWriter& writer) { ncx(writer, identifier); });
        if (cover_) zipXml(zip, "EPUB/cover.xhtml", [&](XmlWriter& writer) {
            xhtml(writer, title(document_));
            writer.start("section").attribute("epub:type", "cover").start("p");
            image(writer, document_.blocks.front().content[1]);
            writer.end().end().end().end();
        });
        for (current_ = 0; current_ < chapters_.size(); ++current_) {
            const auto& chapter = chapters_[current_];
            zipXml(zip, "EPUB/" + chapterFile(current_), [&](XmlWriter& writer) {
                xhtml(writer, chapter.title);
                epubBlocks(writer, std::span(document_.blocks).subspan(chapter.begin, chapter.end - chapter.begin), chapter.begin);
                writer.end().end();
            });
        }
        if (!document_.notes.empty()) zipXml(zip, "EPUB/notes.xhtml", [&](XmlWriter& writer) {
            xhtml(writer, title(document_));
            for (std::size_t index = 0; index < document_.notes.size(); ++index) {
                writer.start("aside").attribute("epub:type", "footnote").attribute("id", id("note-", index));
                if (document_.notes[index].empty()) writer.start("p").start("br").end().end();
                epubBlocks(writer, document_.notes[index]);
                writer.end();
            }
            writer.end().end();
        });
        for (std::size_t index = 0; index < assets_.size(); ++index) {
            checkStop(stop_);
            if (!assets_[index].name.empty()) need(zip.add("EPUB/" + assets_[index].name, document_.pictures[index].bytes, stored));
        }
        need(zip.finish());
    }

    Document document_;
    std::stop_token stop_;
    bool epub_;
    std::size_t begin_ = 0, current_ = 0, nodes_ = 0;
    std::uint64_t textSize_ = 0, outputMarkup_ = 0;
    std::optional<std::size_t> cover_;
    std::vector<Asset> assets_;
    std::vector<Chapter> chapters_;
    std::vector<Toc> toc_;
    std::map<std::string_view, Destination, std::less<>> anchors_;
    std::map<const Inline*, const Destination*> locations_;
};

}

Result<Converted> writeFb2(Document document, const std::filesystem::path& path, const ConvertOptions& options) {
    return books::guarded([&] { return Export(std::move(document), options.stop, false).write(path); });
}

Result<Converted> writeEpub(Document document, const std::filesystem::path& path, const ConvertOptions& options) {
    return books::guarded([&] { return Export(std::move(document), options.stop, true).write(path); });
}

}
