#include "docx_text.h"
#include "html_read_picture.h"
#include "html_read_style.h"

#include "formats/markdown.h"

#include <limits>

namespace mt::documents {
namespace {

using namespace docx_text_detail;
using formats::HtmlNode;

std::string_view attribute(const HtmlNode& node, std::string_view key) { return node.attribute(key).value_or(""); }

bool skipped(std::string_view name) {
    return oneOf(name, {"script", "style", "head", "title", "meta", "link", "base", "template", "noscript", "iframe", "object",
        "embed", "svg", "canvas", "video", "audio", "input", "select", "textarea"});
}

int heading(std::string_view name) {
    return name.size() == 2 && name[0] == 'h' && name[1] >= '1' && name[1] <= '6' ? name[1] - '0' : 0;
}

bool paragraph(std::string_view name) {
    return heading(name) || oneOf(name, {"p", "pre", "dt", "dd", "figcaption", "caption", "address"});
}

bool container(std::string_view name) {
    return oneOf(name, {"html", "body", "article", "aside", "div", "section", "nav", "main", "header", "footer", "figure",
        "blockquote", "details", "summary", "dl", "form", "fieldset", "center"});
}

HtmlNode cleanMath(const HtmlNode& node) {
    HtmlNode result;
    result.kind = node.kind;
    result.name = node.name;
    result.text = node.text;
    for (const auto& item : node.attributes) if (safeMathAttribute(item.name)) result.attributes.push_back(item);
    for (const auto& child : node.children) {
        if (child.kind == HtmlNode::Kind::Text || (child.kind == HtmlNode::Kind::Element && safeMathElement(child.name))) result.children.push_back(cleanMath(child));
    }
    return result;
}

Inline textRun(std::string text) {
    Inline result;
    result.text = std::move(text);
    return result;
}

struct Context {
    HtmlStyle style;
    std::string link;
    int quote = 0;
    int listLevel = 0;
    std::uint32_t list = 0;
};

Block blockFor(const Context& context, const HtmlBox& box, Block::Kind kind, int level) {
    Block block;
    block.kind = kind;
    block.level = level;
    block.quote = context.quote;
    block.align = context.style.align;
    block.leftPt = box.margin[3].value_or(0) + box.padding[3].value_or(0);
    block.rightPt = box.margin[1].value_or(0) + box.padding[1].value_or(0);
    block.beforePt = box.margin[0].value_or(0) + box.padding[0].value_or(0);
    block.afterPt = box.margin[2].value_or(0) + box.padding[2].value_or(0);
    block.firstPt = box.indent;
    block.linePt = context.style.linePt;
    block.lineFactor = context.style.lineFactor;
    block.background = box.background;
    block.pageBreakBefore = box.breakBefore;
    block.edges = box.edges;
    return block;
}

class Flow {
public:
    Flow(std::vector<Block>& blocks, Block block, std::optional<ListItem> item = {})
        : blocks_(blocks), prototype_(std::move(block)), block_(prototype_), item_(std::move(item)) {}

    void flush(bool always = false) {
        if (always || !block_.content.empty() || item_) {
            block_.item = std::exchange(item_, {});
            blocks_.push_back(std::move(block_));
            block_ = prototype_;
            block_.pageBreakBefore = false;
        }
        pendingSpace_ = false;
        lineStart_ = true;
    }

    std::optional<ListItem> takeItem() { return std::exchange(item_, {}); }
    std::vector<Block>& blocks() { return blocks_; }

    void add(Inline value) {
        if (value.kind == Inline::Kind::LineBreak) pendingSpace_ = false;
        else if (value.kind != Inline::Kind::Anchor) putSpace();
        if (value.kind != Inline::Kind::Anchor) lineStart_ = value.kind == Inline::Kind::LineBreak;
        block_.content.push_back(std::move(value));
    }

    void text(std::string_view text, const Context& context, std::stop_token stop) {
        if (context.style.pre) {
            putSpace();
            append(formats::withLineEndings(text, formats::LineEnding::Lf), context.style.text, context.link);
            if (!text.empty()) lineStart_ = text.back() == '\n' || text.back() == '\r';
            return;
        }
        if (std::ranges::any_of(text, [](char c) { return !space(c); })) putSpace();
        const bool carried = pendingSpace_;
        std::string normalized;
        for (std::size_t at = 0; at < text.size(); ++at) {
            if (at % 65536 == 0) checkStop(stop);
            const auto c = text[at];
            if (space(c)) pendingSpace_ = !lineStart_;
            else {
                if (pendingSpace_) normalized += ' ';
                normalized += c;
                pendingSpace_ = lineStart_ = false;
            }
        }
        append(normalized, context.style.text, context.link);
        if (pendingSpace_ && !carried) {
            spaceStyle_ = context.style.text;
            spaceLink_ = context.link;
        }
    }

private:
    void putSpace() {
        if (pendingSpace_) append(" ", spaceStyle_, spaceLink_);
        pendingSpace_ = false;
    }

    void append(std::string_view text, const TextStyle& style, const std::string& link) {
        if (text.empty()) return;
        if (!block_.content.empty()) {
            auto& last = block_.content.back();
            if (last.kind == Inline::Kind::Text && last.style == style && last.link == link) {
                last.text += text;
                return;
            }
        }
        auto run = textRun(std::string(text));
        run.style = style;
        run.link = link;
        block_.content.push_back(std::move(run));
    }

    std::vector<Block>& blocks_;
    Block prototype_, block_;
    std::optional<ListItem> item_;
    TextStyle spaceStyle_;
    std::string spaceLink_;
    bool pendingSpace_ = false, lineStart_ = true;
};

class HtmlReader {
public:
    HtmlReader(const ReadOptions& options, std::filesystem::path folder)
        : options_(options), pictures_(document_, options, std::move(folder)) {}

    Document read(const HtmlNode& tree) {
        Context context;
        const auto* root = tree.find("html");
        const auto* body = root ? root->find("body") : nullptr;
        const auto* head = root ? root->find("head") : nullptr;
        if (root) document_.language = attribute(*root, "lang").substr(0, 128);
        if (head) metadata(*head);
        const auto& main = body ? *body : tree;
        const auto box = htmlStyle(main, context.style);
        document_.text = context.style.text;
        if (!box.hidden) {
            Flow flow(document_.blocks, blockFor(context, box, Block::Kind::Paragraph, 0));
            children(main, flow, context, 0);
            flow.flush();
        }
        return std::move(document_);
    }

private:
    void metadata(const HtmlNode& head) {
        for (const auto& node : head.children) {
            if (node.is("title")) document_.title = trim(node.textContent().substr(0, 4096));
            if (node.is("meta") && asciiLower(attribute(node, "name").substr(0, 32)) == "author") {
                document_.author = trim(attribute(node, "content").substr(0, 4096));
            }
        }
    }

    void visit(std::size_t depth, std::size_t count = 1) {
        checkStop(options_.stop);
        if (depth > maxDepth || count > maxNodes - nodes_) limit("HTML");
        nodes_ += count;
    }

    void children(const HtmlNode& node, Flow& flow, const Context& context, std::size_t depth) {
        for (const auto& child : node.children) add(child, flow, context, depth + 1);
    }

    static void anchor(const HtmlNode& node, Flow& flow) {
        const auto id = attribute(node, "id");
        const auto name = id.empty() && node.is("a") ? attribute(node, "name") : id;
        if (name.empty() || name.size() > 128) return;
        auto part = textRun(std::string(name));
        part.kind = Inline::Kind::Anchor;
        flow.add(std::move(part));
    }

    void add(const HtmlNode& node, Flow& flow, Context context, std::size_t depth) {
        visit(depth);
        if (node.kind == HtmlNode::Kind::Text) {
            flow.text(node.text, context, options_.stop);
            return;
        }
        if (node.is("input") && attribute(node, "type") == "checkbox") {
            flow.text(node.attribute("checked") ? "\xe2\x98\x91 " : "\xe2\x98\x90 ", context, options_.stop);
            return;
        }
        if (node.kind != HtmlNode::Kind::Element || skipped(node.name)) return;
        const auto box = htmlStyle(node, context.style);
        if (box.hidden) return;
        if (node.is("ol") || node.is("ul") || node.is("menu")) {
            flow.flush();
            list(node, flow.blocks(), context, depth);
        } else if (node.is("table")) {
            flow.flush();
            table(node, flow.blocks(), context, box, depth);
        } else if (node.is("hr")) {
            flow.flush();
            flow.blocks().push_back(blockFor(context, box, Block::Kind::Rule, 0));
        } else if (paragraph(node.name) || container(node.name)) {
            block(node, flow, context, box, depth);
        } else {
            if (box.background) context.style.text.background = box.background;
            anchor(node, flow);
            inlineNode(node, flow, context, box, depth);
        }
    }

    void block(const HtmlNode& node, Flow& flow, Context context, const HtmlBox& box, std::size_t depth) {
        auto item = flow.takeItem();
        flow.flush();
        const int level = heading(node.name);
        if (level && !node.attribute("style")) context.style.text.bold = true;
        if (node.is("blockquote")) ++context.quote;
        if (node.is("center")) context.style.align = Align::Center;
        const auto kind = level ? Block::Kind::Heading : node.is("pre") ? Block::Kind::Code : Block::Kind::Paragraph;
        Flow inner(flow.blocks(), blockFor(context, box, kind, level), std::move(item));
        anchor(node, inner);
        const auto before = flow.blocks().size();
        children(node, inner, context, depth);
        inner.flush(paragraph(node.name) && flow.blocks().size() == before);
    }

    void inlineNode(const HtmlNode& node, Flow& flow, Context context, const HtmlBox& box, std::size_t depth) {
        if (node.is("br")) {
            Inline part;
            part.kind = Inline::Kind::LineBreak;
            part.style = context.style.text;
            flow.add(std::move(part));
            return;
        }
        if (node.is("img")) {
            const auto index = pictures_.add(attribute(node, "src"));
            const auto alt = attribute(node, "alt").substr(0, 4096);
            if (!index) {
                flow.text(alt, context, options_.stop);
                return;
            }
            auto part = textRun(std::string(alt));
            part.kind = Inline::Kind::Image;
            part.index = *index;
            part.link = context.link;
            part.widthPt = std::max(0.0, box.width.value_or(0));
            part.heightPt = std::max(0.0, box.height.value_or(0));
            flow.add(std::move(part));
            return;
        }
        if (node.is("a")) {
            const auto href = trim(attribute(node, "href"));
            if (safeLink(href)) context.link = href;
            else if (!href.empty()) document_.notice("notice.documents.unsupported_link");
        }
        if (node.is("math")) {
            auto part = textRun(node.textContent());
            part.kind = Inline::Kind::Math;
            part.style = context.style.text;
            part.mathml = formats::writeHtml(cleanMath(node));
            flow.add(std::move(part));
            return;
        }
        children(node, flow, context, depth);
    }

    void list(const HtmlNode& node, std::vector<Block>& blocks, Context context, std::size_t depth) {
        const bool ordered = node.is("ol");
        const bool reversed = ordered && node.attribute("reversed").has_value();
        const int count = static_cast<int>(std::ranges::count_if(node.children, [](const auto& child) { return child.is("li"); }));
        int number = decimal<int>(trim(attribute(node, "start"))).value_or(reversed ? count : 1);
        if (context.list == 0) context.list = ++lists_;
        const int level = context.listLevel++;
        for (const auto& child : node.children) {
            visit(depth + 1);
            if (!child.is("li")) continue;
            Context itemStyle = context;
            const auto box = htmlStyle(child, itemStyle.style);
            if (box.hidden) continue;
            if (ordered) number = decimal<int>(trim(attribute(child, "value"))).value_or(number);
            number = std::clamp(number, -999999, 999999);
            const std::string marker = ordered ? std::to_string(number) + "." : "\xe2\x80\xa2";
            const ListItem item{std::min(level, 8), ordered, number, marker, context.list};
            if (level > 8) document_.notice("notice.documents.deep_list");
            Flow inner(blocks, blockFor(itemStyle, box, Block::Kind::Paragraph, 0), item);
            anchor(child, inner);
            children(child, inner, itemStyle, depth + 1);
            inner.flush();
            number += reversed ? -1 : 1;
        }
    }

    void columns(const HtmlNode& node, Block& block, Context context, std::optional<double> inherited = {}) {
        const auto box = htmlStyle(node, context.style);
        if (box.hidden) return;
        const auto width = box.width ? box.width : inherited;
        if (!node.children.empty() && node.is("colgroup")) {
            for (const auto& child : node.children) if (child.is("col")) columns(child, block, context, width);
            return;
        }
        const int span = std::clamp(decimal<int>(trim(attribute(node, "span"))).value_or(1), 1, static_cast<int>(maxColumns));
        if (static_cast<std::size_t>(span) > maxColumns - block.columnsPt.size()) limit("HTML table columns");
        block.columnsPt.insert(block.columnsPt.end(), static_cast<std::size_t>(span), std::max(0.0, width.value_or(0)));
    }

    void table(const HtmlNode& node, std::vector<Block>& blocks, Context context, const HtmlBox& box, std::size_t depth) {
        Block result = blockFor(context, box, Block::Kind::Table, 0);
        std::array<std::size_t, maxColumns> occupied{};
        const auto border = htmlLength(attribute(node, "border")).value_or(node.attribute("border") ? 0.75 : 0);
        const auto padding = htmlLength(attribute(node, "cellpadding"));
        for (const auto& child : node.children) {
            visit(depth + 1);
            if (child.is("caption")) {
                Flow caption(blocks, blockFor(context, {}, Block::Kind::Paragraph, 0));
                add(child, caption, context, depth + 1);
            } else if (child.is("colgroup") || child.is("col")) columns(child, result, context);
            else if (oneOf(child.name, {"thead", "tbody", "tfoot"})) {
                auto group = context;
                if (htmlStyle(child, group.style).hidden) continue;
                const auto count = std::ranges::count_if(child.children, [](const auto& element) { return element.is("tr"); });
                const auto end = result.rows.size() + static_cast<std::size_t>(count);
                for (const auto& row : child.children) if (row.is("tr")) {
                    if (!tableRow(row, result, occupied, group, depth + 2, end, child.is("thead"), border, padding)) continue;
                }
                occupied.fill(0);
                capSpans(result, result.rows.size() - std::min(result.rows.size(), static_cast<std::size_t>(count)));
            }
        }
        if (result.rows.empty()) return;
        if (box.width && !result.columnsPt.empty()) {
            const auto missing = std::ranges::count(result.columnsPt, 0.0);
            double known = 0;
            for (const auto width : result.columnsPt) known += width;
            if (missing) for (auto& width : result.columnsPt) if (width == 0) width = std::max(0.0, *box.width - known) / static_cast<double>(missing);
        }
        blocks.push_back(std::move(result));
    }

    static void capSpans(Block& table, std::size_t from) {
        for (std::size_t at = from; at < table.rows.size(); ++at) for (auto& cell : table.rows[at].cells) {
            cell.rows = std::min(cell.rows, static_cast<int>(table.rows.size() - at));
        }
    }

    bool tableRow(const HtmlNode& node, Block& table, std::array<std::size_t, maxColumns>& occupied, Context context,
        std::size_t depth, std::size_t groupEnd, bool header, double border, std::optional<double> padding) {
        visit(depth);
        const auto props = htmlStyle(node, context.style);
        if (props.hidden) return false;
        const auto rowAt = table.rows.size();
        Row row;
        row.header = header;
        row.heightPt = std::max(0.0, props.height.value_or(0));
        std::size_t column = 0;
        for (const auto& child : node.children) {
            visit(depth + 1);
            if (!child.is("td") && !child.is("th")) continue;
            auto inner = context;
            const auto box = htmlStyle(child, inner.style);
            if (box.hidden) continue;
            const auto span = std::clamp(decimal<int>(trim(attribute(child, "colspan"))).value_or(1), 1, static_cast<int>(maxColumns));
            const auto last = placeCell(row, occupied, column, rowAt, static_cast<std::size_t>(span));
            Cell cell;
            cell.columns = span;
            const int remaining = static_cast<int>(groupEnd - rowAt);
            const int rows = decimal<int>(trim(attribute(child, "rowspan"))).value_or(1);
            cell.rows = rows == 0 ? remaining : std::clamp(rows, 1, remaining);
            cell.background = box.background ? box.background : props.background;
            cell.edges = box.edges;
            cell.vertical = box.vertical;
            for (std::size_t side = 0; side < 4; ++side) {
                cell.paddingPt[side] = std::max(0.0, box.padding[side].value_or(padding.value_or(cell.paddingPt[side])));
                if (border > 0 && !child.attribute("style")) cell.edges[side].widthPt = border;
            }
            if (table.columnsPt.size() < last) table.columnsPt.resize(last);
            for (; column < last; ++column) {
                occupied[column] = rowAt + static_cast<std::size_t>(cell.rows);
                if (box.width && table.columnsPt[column] == 0) table.columnsPt[column] = std::max(0.0, *box.width) / span;
            }
            Flow flow(cell.blocks, blockFor(inner, {}, Block::Kind::Paragraph, 0));
            anchor(child, flow);
            children(child, flow, inner, depth + 1);
            flow.flush();
            row.cells.push_back(std::move(cell));
        }
        table.rows.push_back(std::move(row));
        return true;
    }

    static std::size_t placeCell(Row& row, const std::array<std::size_t, maxColumns>& occupied,
        std::size_t& column, std::size_t rowAt, std::size_t span) {
        for (;;) {
            while (column < maxColumns && occupied[column] > rowAt) ++column;
            if (span > maxColumns - column) limit("HTML table columns");
            const auto end = column + span;
            auto next = column;
            while (next < end && occupied[next] <= rowAt) ++next;
            if (next == end) return end;
            Cell gap;
            gap.columns = static_cast<int>(next - column);
            row.cells.push_back(std::move(gap));
            column = next + 1;
        }
    }

    const ReadOptions& options_;
    Document document_;
    HtmlPictures pictures_;
    std::size_t nodes_ = 0;
    std::uint32_t lists_ = 0;
};

std::size_t inputLimit(const ReadOptions& options) {
    return static_cast<std::size_t>(std::min({options.maxXmlBytes, std::uint64_t{128} << 20, static_cast<std::uint64_t>(std::numeric_limits<std::size_t>::max())}));
}

formats::Bytes inputBytes(const std::filesystem::path& path, const ReadOptions& options) {
    checkStop(options.stop);
    auto opened = formats::InputFile::open(path);
    if (!opened) throw Error{"error.documents.read_input", opened.error().detail};
    const auto length = (*opened)->size();
    if (length > inputLimit(options)) limit("input bytes");
    formats::Bytes bytes(static_cast<std::size_t>(length));
    for (std::size_t at = 0; at < bytes.size();) {
        checkStop(options.stop);
        const auto count = std::min<std::size_t>(bytes.size() - at, 65536);
        if (auto read = (*opened)->readAt(at, std::span(bytes).subspan(at, count)); !read) throw Error{"error.documents.read_input", read.error().detail};
        at += count;
    }
    return bytes;
}

void preflight(std::string_view html, const ReadOptions& options) {
    formats::HtmlTokenizer tokenizer(html);
    for (std::size_t tokens = 0; tokens < maxNodes; ++tokens) {
        checkStop(options.stop);
        const auto& token = tokenizer.next();
        if (token.kind == formats::HtmlTokenKind::End) return;
        if (token.attributes.size() > 128) limit("HTML attributes");
    }
    limit("HTML tokens");
}

Document parse(std::string_view html, const ReadOptions& options, const std::filesystem::path& folder = {}) {
    checkStop(options.stop);
    const auto maxBytes = inputLimit(options);
    if (html.size() > maxBytes) limit("HTML bytes");
    if (html.starts_with("\xef\xbb\xbf")) html.remove_prefix(3);
    preflight(html, options);
    auto tree = formats::parseHtml(html, {.maxBytes = maxBytes, .maxDepth = maxDepth, .stop = options.stop});
    if (!tree) {
        if (tree.cancelled()) throw tree.error();
        throw Error{"error.documents.read_input", tree.error().detail};
    }
    auto document = HtmlReader(options, folder).read(*tree);
    checkStop(options.stop);
    return document;
}

std::filesystem::path parent(const std::filesystem::path& path) {
    std::error_code error;
    auto absolute = std::filesystem::absolute(path, error);
    auto name = absolute.lexically_normal().native();
    if (name.starts_with(L"\\\\?\\") && !name.starts_with(L"\\\\?\\UNC\\")) name.erase(0, 4);
    return error ? std::filesystem::path{} : std::filesystem::path(name).parent_path();
}

template<class Action>
Result<Document> readInput(Action action) {
    try {
        return action();
    } catch (const Error& error) {
        return error;
    } catch (const std::bad_alloc&) {
        return Error{"error.documents.structure_limit", {}};
    }
}

formats::DecodedText decoded(Result<formats::DecodedText> text) {
    if (!text) throw Error{"error.documents.read_input", text.error().detail};
    return std::move(*text);
}

}

Result<Document> readHtml(const std::filesystem::path& path, const ReadOptions& options) {
    return readInput([&] {
        const auto text = decoded(formats::decodeHtml(inputBytes(path, options)));
        auto document = parse(text.utf8, options, parent(path));
        if (text.invalidSequences) document.notice("notice.documents.text_replacement");
        return document;
    });
}

Result<Document> readHtml(std::string_view utf8, const ReadOptions& options) {
    return readInput([&] { return parse(utf8, options); });
}

Result<Document> readMarkdown(const std::filesystem::path& path, const ReadOptions& options) {
    return readInput([&] {
        const auto text = decoded(formats::decodeText(inputBytes(path, options)));
        const auto markup = formats::markdownToHtml(text.utf8, {.rawHtml = formats::RawHtml::Keep,
            .maxBytes = inputLimit(options), .stop = options.stop});
        if (!markup) {
            if (markup.cancelled()) throw markup.error();
            throw Error{"error.documents.read_input", markup.error().detail};
        }
        auto document = parse(*markup, options, parent(path));
        if (text.invalidSequences) document.notice("notice.documents.text_replacement");
        return document;
    });
}

Result<Document> readText(const std::filesystem::path& path, const ReadOptions& options) {
    return readInput([&] {
        const auto text = decoded(formats::decodeText(inputBytes(path, options)));
        if (text.utf8.size() > inputLimit(options)) limit("text bytes");
        Document document;
        if (text.invalidSequences) document.notice("notice.documents.text_replacement");
        for (std::size_t start = 0; start < text.utf8.size();) {
            checkStop(options.stop);
            if (document.blocks.size() >= maxNodes) limit("text lines");
            const auto end = text.utf8.find_first_of("\r\n", start);
            Block block;
            block.content.push_back(textRun(text.utf8.substr(start, end == std::string::npos ? end : end - start)));
            document.blocks.push_back(std::move(block));
            if (end == std::string::npos) break;
            start = end + 1;
            if (text.utf8[end] == '\r' && start < text.utf8.size() && text.utf8[start] == '\n') ++start;
        }
        checkStop(options.stop);
        return document;
    });
}

}
