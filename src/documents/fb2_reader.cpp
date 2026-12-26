#include "books_detail.h"

#include "formats/detail.h"

#include <algorithm>
#include <array>

namespace mt::documents {
namespace {

using namespace books;

constexpr std::string_view invalid = "error.documents.not_fb2";

int digit(char letter) {
    if (letter >= 'A' && letter <= 'Z') return letter - 'A';
    if (letter >= 'a' && letter <= 'z') return letter - 'a' + 26;
    if (letter >= '0' && letter <= '9') return letter - '0' + 52;
    if (letter == '+') return 62;
    if (letter == '/') return 63;
    return -1;
}

std::optional<formats::Bytes> decode(const XmlNode& node, Pictures& pictures, std::stop_token stop) {
    std::size_t count = 0, checked = 0;
    for (const auto& child : node.children) {
        if (child.kind != XmlNode::Kind::Text) return {};
        for (const char letter : child.text) {
            if (++checked % 4096 == 0) checkStop(stop);
            if (!formats::detail::isSpace(letter)) ++count;
        }
    }
    if (count == 0 || count % 4 != 0 || !pictures.permits(count / 4 * 3 - 2)) return {};
    formats::Bytes bytes;
    bytes.reserve(count / 4 * 3);
    std::array<int, 4> group{};
    std::size_t at = 0, processed = 0;
    for (const auto& child : node.children) {
        for (const char letter : child.text) {
            if (++checked % 4096 == 0) checkStop(stop);
            if (formats::detail::isSpace(letter)) continue;
            ++processed;
            group[at++] = letter == '=' ? -2 : digit(letter);
            if (at != group.size()) continue;
            at = 0;
            const auto [a, b, c, d] = group;
            if (a < 0 || b < 0 || c == -1 || d == -1 || (c < 0 && d >= 0)
                || ((c < 0 || d < 0) && processed != count)) return {};
            bytes.push_back(static_cast<std::uint8_t>((a << 2) | (b >> 4)));
            if (c >= 0) bytes.push_back(static_cast<std::uint8_t>((b << 4) | (c >> 2)));
            if (d >= 0) bytes.push_back(static_cast<std::uint8_t>((c << 6) | d));
        }
    }
    return bytes;
}

formats::Bytes fb2Bytes(const std::filesystem::path& path, const ReadOptions& options, std::uint64_t limit) {
    const auto file = need(formats::InputFile::open(path));
    std::array<std::uint8_t, 2> prefix{};
    if (file->size() >= prefix.size()) need(file->readAt(0, prefix));
    if (prefix[0] == 'P' && prefix[1] == 'K') {
        const auto zip = archive(path, invalid, options.stop);
        const formats::ZipEntry* book = nullptr;
        for (const auto& entry : zip.entries()) {
            checkStop(options.stop);
            const auto name = std::string_view(entry.name);
            if (entry.directory || entry.link || name.size() < 4 || !formats::detail::startsWithNoCase(name.substr(name.size() - 4), ".fb2")) continue;
            if (book) fail("error.documents.fb2_multiple");
            book = &entry;
        }
        if (!book) fail(invalid);
        if (book->size > limit) fail("error.documents.book_limit");
        return need(zip.read(*book, limit, options.stop), invalid);
    }
    if (file->size() > limit) fail("error.documents.book_limit");
    formats::MemorySink bytes(limit);
    need(formats::copyAll(*file, bytes, options.stop));
    return bytes.take();
}

class Fb2Reader {
public:
    explicit Fb2Reader(const ReadOptions& options) : stop_(options.stop), pictures_(document_, options) {}

    Document read(const XmlNode& root) {
        if (root.localName() != "FictionBook" || (!root.uri.empty() && root.uri != "http://www.gribuser.ru/xml/fictionbook/2.0")) fail(invalid);
        if (!root.child("body")) fail(invalid);
        for (const auto& node : root.children) {
            checkStop(stop_);
            if (node.localName() == "binary" && !attr(node, "id").empty()) binaries_.try_emplace(attr(node, "id"), &node);
        }
        if (const auto* description = root.child("description")) metadata(*description);
        for (const auto& node : root.children) {
            checkStop(stop_);
            if (node.localName() != "body") continue;
            const auto name = attr(node, "name");
            if (name == "notes" || name == "footnotes" || name == "comments") readNotes(node);
            else blocks(node, document_.blocks, 1, 0);
        }
        targets_.finish(document_, stop_);
        return std::move(document_);
    }

private:
    void metadata(const XmlNode& description) {
        const auto* info = description.child("title-info");
        if (!info) return;
        if (const auto* title = info->child("book-title")) document_.title = compact(title->textContent());
        if (const auto* language = info->child("lang")) document_.language = compact(language->textContent());
        for (const auto& node : info->children) {
            checkStop(stop_);
            if (node.kind != XmlNode::Kind::Element) continue;
            if (node.localName() == "author") {
                std::string name;
                for (const auto field : {"first-name", "middle-name", "last-name"}) {
                    if (const auto* part = node.child(field)) {
                        const auto value = compact(part->textContent());
                        if (!value.empty()) name += (name.empty() ? "" : " ") + value;
                    }
                }
                if (name.empty()) if (const auto* nickname = node.child("nickname")) name = compact(nickname->textContent());
                if (!name.empty()) document_.author += (document_.author.empty() ? "" : "; ") + name;
                if (node.child("home-page") || node.child("email") || node.child("id") || (!name.empty() && node.child("nickname") && node.child("first-name"))) {
                    document_.notice("notice.documents.book_metadata");
                }
            } else if (node.localName() != "book-title" && node.localName() != "lang" && node.localName() != "coverpage"
                && !(node.localName() == "genre" && node.textContent() == "unrecognised")) document_.notice("notice.documents.book_metadata");
        }
        for (const auto& node : description.children) {
            if (node.kind == XmlNode::Kind::Element && node.localName() != "title-info") document_.notice("notice.documents.book_metadata");
        }
        if (const auto* coverPage = info->child("coverpage")) {
            if (const auto* image = coverPage->child("image")) {
                if (auto index = picture(href(*image))) addCover(document_, *index, attr(*image, "alt"));
            }
        }
    }

    std::optional<std::size_t> picture(std::string_view url) {
        if (!url.starts_with('#') || url.size() > maxAddress) {
            document_.notice("notice.documents.external_picture");
            return {};
        }
        const auto id = url.substr(1);
        auto [at, inserted] = loaded_.try_emplace(id);
        if (!inserted) return at->second;
        if (loaded_.size() > maxNodes) fail("error.documents.book_limit");
        const auto binary = binaries_.find(id);
        if (binary == binaries_.end()) document_.notice("notice.documents.broken_picture");
        else if (auto bytes = decode(*binary->second, pictures_, stop_)) at->second = pictures_.add(std::string(id), std::move(*bytes));
        else document_.notice("notice.documents.broken_picture");
        return at->second;
    }

    void readNotes(const XmlNode& body) {
        for (const auto& node : body.children) {
            checkStop(stop_);
            if (node.localName() != "section") continue;
            if (document_.notes.size() == maxNodes) fail("error.documents.book_limit");
            const auto id = attr(node, "id");
            if (!id.empty() && id.size() <= maxAddress) targets_.note({{}, std::string(id)}, document_.notes.size());
            document_.notes.emplace_back();
            blocks(node, document_.notes.back(), 1, 0);
        }
    }

    void anchor(const XmlNode& node, std::vector<Inline>& out) {
        const auto id = attr(node, "id");
        if (!id.empty() && id.size() <= maxAddress) targets_.anchor(out, {{}, std::string(id)});
    }

    void inlineNode(const XmlNode& node, std::vector<Inline>& out, TextStyle style = {}, std::string_view link = {}) {
        checkStop(stop_);
        if (node.kind == XmlNode::Kind::Text) {
            auto text = makeInline(Inline::Kind::Text, node.text);
            text.style = std::move(style);
            text.link = link;
            out.push_back(std::move(text));
            return;
        }
        anchor(node, out);
        const auto name = node.localName();
        if (name == "image") {
            auto image = makeInline(Inline::Kind::Image, attr(node, "alt"));
            if (auto index = picture(href(node))) {
                image.index = *index;
                image.link = link;
                out.push_back(std::move(image));
            } else if (!image.text.empty()) out.push_back(makeInline(Inline::Kind::Text, image.text));
            return;
        }
        std::string target;
        if (name == "a") {
            const auto url = href(node);
            if (url.starts_with('#') && url.size() <= maxAddress) target = targets_.link({{}, std::string(url.substr(1))});
            else if (webLink(url)) target = url;
            else if (!url.empty()) document_.notice("notice.documents.book_link");
            link = target;
            if (attr(node, "type") == "note" && target.starts_with('#')) {
                auto note = makeInline(Inline::Kind::Note, compact(node.textContent()));
                note.link = target;
                out.push_back(std::move(note));
                return;
            }
        }
        if (name == "strong") style.bold = true;
        if (name == "emphasis") style.italic = true;
        if (name == "strikethrough") style.strike = true;
        if (name == "code") style.code = true;
        if (name == "sup") style.script = Script::Superscript;
        if (name == "sub") style.script = Script::Subscript;
        if (name == "style") document_.notice("notice.documents.book_layout");
        for (const auto& child : node.children) inlineNode(child, out, style, link);
    }

    void verse(const XmlNode& node, std::vector<Inline>& out) {
        bool needLine = false;
        for (const auto& line : node.children) {
            checkStop(stop_);
            const auto tag = line.localName();
            if (tag != "v" && tag != "title" && tag != "subtitle" && tag != "text-author" && tag != "date") continue;
            if (needLine) addBreak(out);
            inlineNode(line, out);
            needLine = true;
        }
    }

    void poem(const XmlNode& node, Block& block) {
        block.kind = Block::Kind::Code;
        bool stanza = false;
        anchor(node, block.content);
        for (const auto& child : node.children) {
            checkStop(stop_);
            const auto name = child.localName();
            if (name != "stanza" && name != "title" && name != "subtitle" && name != "text-author" && name != "date") continue;
            if (stanza) {
                addBreak(block.content);
                if (name == "stanza") addBreak(block.content);
            }
            if (name == "stanza" || name == "title") verse(child, block.content);
            else inlineNode(child, block.content);
            stanza = true;
            if (name != "stanza") document_.notice("notice.documents.book_poem");
        }
    }

    void table(const XmlNode& node, Block& block) {
        block.kind = Block::Kind::Table;
        anchor(node, block.content);
        for (const auto& tr : node.children) {
            checkStop(stop_);
            if (tr.localName() != "tr") continue;
            Row row;
            row.header = true;
            for (const auto& td : tr.children) {
                const auto tag = td.localName();
                if (tag != "td" && tag != "th") continue;
                row.header = row.header && tag == "th";
                Cell cell;
                cell.columns = span(attr(td, "colspan"));
                cell.rows = span(attr(td, "rowspan"));
                cell.blocks.emplace_back();
                inlineNode(td, cell.blocks.back().content);
                row.cells.push_back(std::move(cell));
            }
            if (!row.cells.empty()) block.rows.push_back(std::move(row));
        }
    }

    void blocks(const XmlNode& parent, std::vector<Block>& out, int level, int quote) {
        Block start;
        start.quote = quote;
        anchor(parent, start.content);
        if (!start.content.empty()) out.push_back(std::move(start));
        const int next = level + (parent.localName() == "section" && parent.child("title") != nullptr ? 1 : 0);
        for (const auto& node : parent.children) {
            checkStop(stop_);
            if (node.kind != XmlNode::Kind::Element) continue;
            const auto tag = node.localName();
            if (tag == "section" || tag == "cite" || tag == "epigraph" || tag == "annotation") {
                blocks(node, out, tag == "section" ? next : level, quote + (tag == "cite" || tag == "epigraph" ? 1 : 0));
                continue;
            }
            Block block;
            block.quote = quote;
            if (tag == "title") {
                block.kind = Block::Kind::Heading;
                block.level = std::min(level, 6);
                anchor(node, block.content);
                bool first = true;
                for (const auto& paragraph : node.children) {
                    if (paragraph.localName() != "p" && paragraph.localName() != "empty-line") continue;
                    if (!first) addBreak(block.content);
                    inlineNode(paragraph, block.content);
                    first = false;
                }
            } else if (tag == "subtitle") {
                block.kind = Block::Kind::Heading;
                block.level = std::min(level + 1, 6);
                inlineNode(node, block.content);
            } else if (tag == "poem") poem(node, block);
            else if (tag == "table") table(node, block);
            else if (tag == "p" || tag == "image" || tag == "text-author" || tag == "empty-line") inlineNode(node, block.content);
            else {
                document_.notice("notice.documents.book_layout");
                inlineNode(node, block.content);
            }
            out.push_back(std::move(block));
        }
    }

    Document document_;
    std::stop_token stop_;
    Pictures pictures_;
    Targets targets_;
    std::map<std::string_view, const XmlNode*, std::less<>> binaries_;
    std::map<std::string_view, std::optional<std::size_t>, std::less<>> loaded_;
};

}

Result<Document> readFb2(const std::filesystem::path& path, const ReadOptions& options) {
    return books::guarded([&] {
        checkStop(options.stop);
        const auto limit = std::min(options.maxXmlBytes, maxMarkup);
        const auto bytes = fb2Bytes(path, options, limit);
        return Fb2Reader(options).read(xml(bytes, limit, options.stop, invalid));
    });
}

}
