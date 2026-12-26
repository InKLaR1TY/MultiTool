#include "markdown_detail.h"

#include "detail.h"
#include "html_detail.h"

#include <algorithm>

namespace mt::formats {

namespace {

using detail::Inline;
using detail::isSpace;

constexpr std::size_t maxNesting = 100;
constexpr std::size_t maxColumns = 1000;
constexpr std::size_t maxPaddedCells = 200000;
constexpr std::size_t minExpansion = 100000;

enum class BlockType { Document, Quote, List, Item, Paragraph, Heading, Code, Html, Rule, Table, Footnote };
enum class Align { None, Left, Center, Right };

struct ListData {
    bool ordered = false;
    char bullet = 0;
    char delimiter = 0;
    long long start = 1;
    std::size_t padding = 0;
    std::size_t markerOffset = 0;
    bool tight = true;
};

struct Block {
    BlockType type = BlockType::Document;
    Block* parent = nullptr;
    std::vector<std::unique_ptr<Block>> children;
    std::string text;
    std::string info;
    std::string label;
    bool open = true;
    bool lastLineBlank = false;
    std::size_t startLine = 0;
    int level = 0;
    bool fenced = false;
    char fenceLetter = 0;
    std::size_t fenceLength = 0;
    std::size_t fenceOffset = 0;
    int htmlKind = 0;
    ListData list;
    std::vector<Align> columns;
    std::vector<std::string> rows;

    Block* lastChild() const { return children.empty() ? nullptr : children.back().get(); }
};

bool acceptsLines(const Block& block) {
    return block.type == BlockType::Paragraph || block.type == BlockType::Code || block.type == BlockType::Html || block.type == BlockType::Table;
}

bool canContain(BlockType parent, BlockType child) {
    if (parent == BlockType::List) return child == BlockType::Item;
    if (child == BlockType::Item) return false;
    if (child == BlockType::Footnote) return parent == BlockType::Document;
    return parent == BlockType::Document || parent == BlockType::Quote || parent == BlockType::Item || parent == BlockType::Footnote;
}

bool isBlank(std::string_view text) {
    return text.find_first_not_of(" \t\n") == text.npos;
}

std::string_view trimmed(std::string_view text) {
    const std::size_t start = text.find_first_not_of(" \t\n");
    if (start == text.npos) return {};
    return text.substr(start, text.find_last_not_of(" \t\n") - start + 1);
}

std::vector<std::string> splitRow(std::string_view line) {
    line = trimmed(line);
    if (line.starts_with('|')) line.remove_prefix(1);
    std::vector<std::string> cells(1);
    for (std::size_t position = 0; position < line.size(); ++position) {
        if (line[position] == '\\' && position + 1 < line.size()) {
            if (line[position + 1] != '|') cells.back() += '\\';
            cells.back() += line[++position];
        } else if (line[position] == '|') {
            if (position + 1 == line.size()) break;
            cells.emplace_back();
        } else {
            cells.back() += line[position];
        }
    }
    for (std::string& cell : cells) cell = trimmed(cell);
    return cells;
}

std::vector<Align> parseDelimiterRow(std::string_view line) {
    if (line.find('-') == line.npos || line.find_first_not_of("|:- \t") != line.npos) return {};
    if (line.find('|') == line.npos && line.find(':') == line.npos) return {};
    std::vector<Align> columns;
    for (const std::string& cell : splitRow(line)) {
        const bool left = cell.starts_with(':');
        const bool right = cell.size() > 1 && cell.ends_with(':');
        const std::string_view dashes = std::string_view(cell).substr(left, cell.size() - left - right);
        if (dashes.empty() || dashes.find_first_not_of('-') != dashes.npos) return {};
        columns.push_back(left && right ? Align::Center : left ? Align::Left : right ? Align::Right : Align::None);
        if (columns.size() > maxColumns) return {};
    }
    return columns;
}

int htmlBlockKind(std::string_view line, bool afterParagraph) {
    using detail::startsWithNoCase;
    if (!line.starts_with('<')) return 0;
    const auto tagEnd = [&](std::size_t position) { return position >= line.size() || isSpace(line[position]) || line[position] == '>'; };
    for (const std::string_view name : {"<script", "<pre", "<textarea", "<style"}) {
        if (startsWithNoCase(line, name) && tagEnd(name.size())) return 1;
    }
    if (line.starts_with("<!--")) return 2;
    if (line.starts_with("<?")) return 3;
    if (line.starts_with("<![CDATA[")) return 5;
    if (line.starts_with("<!") && line.size() > 2 && detail::isAlpha(line[2])) return 4;
    const std::size_t start = line.starts_with("</") ? 2 : 1;
    std::size_t end = start;
    std::string name;
    while (end < line.size() && detail::isAlnum(line[end])) name += detail::lower(line[end++]);
    const bool complete = tagEnd(end) || line.substr(end).starts_with("/>");
    if (complete && (detail::isHeading(name) || detail::oneOf(name, {"address", "article", "aside", "base", "basefont", "blockquote", "body",
            "caption", "center", "col", "colgroup", "dd", "details", "dialog", "dir", "div", "dl", "dt", "fieldset", "figcaption", "figure",
            "footer", "form", "frame", "frameset", "head", "header", "hr", "html", "iframe", "legend", "li", "link", "main", "menu", "menuitem",
            "nav", "noframes", "ol", "optgroup", "option", "p", "param", "search", "section", "summary", "table", "tbody", "td", "tfoot", "th",
            "thead", "title", "tr", "track", "ul"}))) return 6;
    if (afterParagraph) return 0;
    std::size_t length = detail::matchOpenTag(line, 0);
    if (!length) length = detail::matchCloseTag(line, 0);
    return length && isBlank(line.substr(length)) ? 7 : 0;
}

bool htmlBlockEnds(int kind, std::string_view line) {
    switch (kind) {
    case 1: {
        std::string lower(line);
        for (char& letter : lower) letter = detail::lower(letter);
        for (const std::string_view mark : {"</script>", "</pre>", "</textarea>", "</style>"}) {
            if (lower.find(mark) != lower.npos) return true;
        }
        return false;
    }
    case 2: return line.find("-->") != line.npos;
    case 3: return line.find("?>") != line.npos;
    case 4: return line.find('>') != line.npos;
    case 5: return line.find("]]>") != line.npos;
    default: return false;
    }
}

bool isRule(std::string_view line) {
    char mark = 0;
    std::size_t count = 0;
    for (const char letter : line) {
        if (letter == ' ' || letter == '\t') continue;
        if ((letter != '*' && letter != '-' && letter != '_') || (mark && letter != mark)) return false;
        mark = letter;
        ++count;
    }
    return count >= 3;
}

class BlockParser {
public:
    explicit BlockParser(const MarkdownOptions& options) : options_(options) { tip_ = &document_; }

    void parse(std::string_view text) {
        references_.expansionLeft = std::max(text.size(), minExpansion);
        for (std::size_t position = 0; position < text.size();) {
            if (++lineNumber_ % 4096 == 0) detail::checkStop(options_.stop);
            std::size_t end = text.find('\n', position);
            if (end == text.npos) end = text.size();
            readLine(text.substr(position, end - position));
            position = end + 1;
        }
        while (tip_) finalize(tip_);
    }

    Block& document() { return document_; }
    const detail::MarkdownReferences& references() const { return references_; }

private:
    enum class Continue { Yes, No, LineDone };
    enum class Start { None, Container, Leaf };

    char peek(std::size_t position) const { return position < line_.size() ? line_[position] : '\0'; }

    void findNext() {
        nextOffset_ = offset_;
        nextColumn_ = column_;
        while (nextOffset_ < line_.size()) {
            if (line_[nextOffset_] == ' ') {
                ++nextOffset_;
                ++nextColumn_;
            } else if (line_[nextOffset_] == '\t') {
                ++nextOffset_;
                nextColumn_ += 4 - nextColumn_ % 4;
            } else {
                break;
            }
        }
        blank_ = nextOffset_ == line_.size();
        indent_ = nextColumn_ - column_;
        indented_ = indent_ >= 4;
    }

    void advance(std::size_t count, bool columns) {
        while (count && offset_ < line_.size()) {
            if (line_[offset_] == '\t') {
                const std::size_t toStop = 4 - column_ % 4;
                if (columns) {
                    partialTab_ = toStop > count;
                    const std::size_t step = std::min(count, toStop);
                    column_ += step;
                    offset_ += partialTab_ ? 0 : 1;
                    count -= step;
                } else {
                    partialTab_ = false;
                    column_ += toStop;
                    ++offset_;
                    --count;
                }
            } else {
                partialTab_ = false;
                ++offset_;
                ++column_;
                --count;
            }
        }
    }

    void advanceToNext() {
        offset_ = nextOffset_;
        column_ = nextColumn_;
        partialTab_ = false;
    }

    bool spaceAt(std::size_t position) const { return peek(position) == ' ' || peek(position) == '\t'; }

    void addLine() {
        if (tip_->type == BlockType::Table) {
            tip_->rows.emplace_back(line_.substr(std::min(offset_, line_.size())));
            return;
        }
        if (partialTab_) {
            ++offset_;
            tip_->text.append(4 - column_ % 4, ' ');
        }
        tip_->text.append(line_.substr(std::min(offset_, line_.size()))).append("\n");
    }

    Block* addChild(BlockType type) {
        while (!canContain(tip_->type, type)) finalize(tip_);
        auto block = std::make_unique<Block>();
        block->type = type;
        block->parent = tip_;
        block->startLine = lineNumber_;
        Block* const result = block.get();
        tip_->children.push_back(std::move(block));
        tip_ = result;
        return result;
    }

    void closeUnmatched() {
        while (oldTip_ != lastMatched_) {
            Block* const parent = oldTip_->parent;
            finalize(oldTip_);
            oldTip_ = parent;
        }
    }

    static bool endsWithBlankLine(const Block* block) {
        while (block) {
            if (block->lastLineBlank) return true;
            if (block->type != BlockType::List && block->type != BlockType::Item) return false;
            block = block->lastChild();
        }
        return false;
    }

    void takeReferences(Block& block) {
        std::size_t position = 0;
        while (position < block.text.size() && block.text[position] == '[') {
            const std::size_t length = detail::parseReference(std::string_view(block.text).substr(position), references_);
            if (!length) break;
            position += length;
        }
        block.text.erase(0, position);
    }

    static void removeChild(Block* block) {
        auto& siblings = block->parent->children;
        const auto place = std::find_if(siblings.rbegin(), siblings.rend(), [&](const auto& child) { return child.get() == block; });
        siblings.erase(std::next(place).base());
    }

    void finalize(Block* block) {
        Block* const parent = block->parent;
        block->open = false;
        tip_ = parent;
        switch (block->type) {
        case BlockType::Paragraph:
            takeReferences(*block);
            if (isBlank(block->text)) removeChild(block);
            break;
        case BlockType::Code:
            if (block->fenced) {
                const std::size_t end = block->text.find('\n');
                block->info = detail::unescapeMarkdown(trimmed(std::string_view(block->text).substr(0, end)));
                block->text.erase(0, end == std::string::npos ? end : end + 1);
            } else {
                while (block->text.ends_with('\n')) block->text.pop_back();
                const std::size_t last = block->text.find_last_not_of(" \t\n");
                const std::size_t end = last == std::string::npos ? 0 : block->text.find('\n', last);
                if (end != std::string::npos) block->text.resize(end);
                block->text += '\n';
            }
            break;
        case BlockType::Html: {
            while (true) {
                const std::size_t last = block->text.find_last_not_of(' ');
                if (last == std::string::npos || block->text[last] != '\n') break;
                block->text.resize(last);
            }
            break;
        }
        case BlockType::List:
            for (std::size_t index = 0; index < block->children.size() && block->list.tight; ++index) {
                const Block& item = *block->children[index];
                const bool lastItem = index + 1 == block->children.size();
                if (!lastItem && endsWithBlankLine(&item)) block->list.tight = false;
                for (std::size_t inner = 0; inner < item.children.size() && block->list.tight; ++inner) {
                    const bool lastInner = inner + 1 == item.children.size();
                    if ((!lastItem || !lastInner) && endsWithBlankLine(item.children[inner].get())) block->list.tight = false;
                }
            }
            break;
        default:
            break;
        }
    }

    Continue continueBlock(Block& block) {
        switch (block.type) {
        case BlockType::Document:
        case BlockType::List:
            return Continue::Yes;
        case BlockType::Quote:
            if (indented_ || peek(nextOffset_) != '>') return Continue::No;
            advanceToNext();
            advance(1, false);
            if (spaceAt(offset_)) advance(1, true);
            return Continue::Yes;
        case BlockType::Item:
            if (blank_) {
                if (block.children.empty()) return Continue::No;
                advanceToNext();
            } else if (indent_ >= block.list.markerOffset + block.list.padding) {
                advance(block.list.markerOffset + block.list.padding, true);
            } else {
                return Continue::No;
            }
            return Continue::Yes;
        case BlockType::Footnote:
            if (blank_) advanceToNext();
            else if (indented_) advance(4, true);
            else return Continue::No;
            return Continue::Yes;
        case BlockType::Heading:
        case BlockType::Rule:
            return Continue::No;
        case BlockType::Code:
            if (block.fenced) {
                if (!indented_ && peek(nextOffset_) == block.fenceLetter) {
                    std::size_t end = nextOffset_;
                    while (peek(end) == block.fenceLetter) ++end;
                    if (end - nextOffset_ >= block.fenceLength && isBlank(line_.substr(end))) {
                        lastMatched_ = &block;
                        while (tip_ != &block) finalize(tip_);
                        finalize(&block);
                        return Continue::LineDone;
                    }
                }
                for (std::size_t left = block.fenceOffset; left && spaceAt(offset_); --left) advance(1, true);
                return Continue::Yes;
            }
            if (indented_) advance(4, true);
            else if (blank_) advanceToNext();
            else return Continue::No;
            return Continue::Yes;
        case BlockType::Html:
            return blank_ && (block.htmlKind == 6 || block.htmlKind == 7) ? Continue::No : Continue::Yes;
        case BlockType::Paragraph:
        case BlockType::Table:
            return blank_ ? Continue::No : Continue::Yes;
        }
        return Continue::No;
    }

    std::optional<ListData> readMarker(const Block& container) {
        if (indent_ >= 4) return std::nullopt;
        ListData data;
        data.markerOffset = indent_;
        const std::string_view rest = line_.substr(nextOffset_);
        std::size_t length = 0;
        if (rest.starts_with('*') || rest.starts_with('+') || rest.starts_with('-')) {
            data.bullet = rest[0];
            length = 1;
        } else {
            while (length < rest.size() && length < 10 && detail::isDigit(rest[length])) ++length;
            if (!length || length > 9 || length >= rest.size() || (rest[length] != '.' && rest[length] != ')')) return std::nullopt;
            data.ordered = true;
            data.start = std::stoll(std::string(rest.substr(0, length)));
            data.delimiter = rest[length++];
            if (container.type == BlockType::Paragraph && data.start != 1) return std::nullopt;
        }
        if (nextOffset_ + length < line_.size() && !spaceAt(nextOffset_ + length)) return std::nullopt;
        if (container.type == BlockType::Paragraph && isBlank(rest.substr(length))) return std::nullopt;

        advanceToNext();
        advance(length, true);
        const std::size_t startColumn = column_;
        const std::size_t startOffset = offset_;
        const bool startPartial = partialTab_;
        do advance(1, true); while (column_ - startColumn < 5 && spaceAt(offset_));
        const bool blankItem = offset_ >= line_.size();
        const std::size_t spaces = column_ - startColumn;
        if (spaces >= 5 || spaces < 1 || blankItem) {
            data.padding = length + 1;
            column_ = startColumn;
            offset_ = startOffset;
            partialTab_ = startPartial;
            if (spaceAt(offset_)) advance(1, true);
        } else {
            data.padding = length + spaces;
        }
        return data;
    }

    std::size_t nesting(const Block* block) const {
        std::size_t depth = 0;
        for (; block; block = block->parent) ++depth;
        return depth;
    }

    Start startBlock(Block*& container, bool canNest) {
        const char first = peek(nextOffset_);
        const std::string_view rest = line_.substr(nextOffset_);
        const bool afterParagraph = container->type == BlockType::Paragraph;
        if (!indented_ && first == '>' && canNest) {
            advanceToNext();
            advance(1, false);
            if (spaceAt(offset_)) advance(1, true);
            closeUnmatched();
            addChild(BlockType::Quote);
            return Start::Container;
        }
        if (!indented_ && first == '#') {
            std::size_t level = 0;
            while (level < rest.size() && rest[level] == '#') ++level;
            if (level <= 6 && (level == rest.size() || rest[level] == ' ' || rest[level] == '\t')) {
                closeUnmatched();
                Block* const heading = addChild(BlockType::Heading);
                heading->level = static_cast<int>(level);
                std::string_view text = trimmed(rest.substr(level));
                const std::size_t last = text.find_last_not_of('#');
                if (last == text.npos) text = {};
                else if (last + 1 < text.size() && (text[last] == ' ' || text[last] == '\t')) text = trimmed(text.substr(0, last));
                heading->text = text;
                offset_ = line_.size();
                return Start::Leaf;
            }
        }
        if (!indented_ && (first == '`' || first == '~')) {
            std::size_t length = 0;
            while (length < rest.size() && rest[length] == first) ++length;
            if (length >= 3 && (first == '~' || rest.find('`', length) == rest.npos)) {
                closeUnmatched();
                Block* const code = addChild(BlockType::Code);
                code->fenced = true;
                code->fenceLength = length;
                code->fenceLetter = first;
                code->fenceOffset = indent_;
                advanceToNext();
                advance(length, false);
                return Start::Leaf;
            }
        }
        if (!indented_ && first == '<') {
            if (const int kind = htmlBlockKind(rest, afterParagraph || container->type == BlockType::Table || (!allClosed_ && !blank_ && tip_->type == BlockType::Paragraph))) {
                closeUnmatched();
                addChild(BlockType::Html)->htmlKind = kind;
                return Start::Leaf;
            }
        }
        if (options_.footnotes && !indented_ && rest.starts_with("[^") && container->type == BlockType::Document) {
            const std::size_t end = rest.find(']');
            if (end != rest.npos && end > 2 && end + 1 < rest.size() && rest[end + 1] == ':' && rest.substr(2, end - 2).find_first_of(" \t[") == rest.npos) {
                closeUnmatched();
                Block* const note = addChild(BlockType::Footnote);
                note->label = detail::normalizeLabel(rest.substr(2, end - 2));
                references_.footnotes.insert(note->label);
                advanceToNext();
                advance(end + 2, false);
                return Start::Container;
            }
        }
        if (options_.tables && !indented_ && afterParagraph) {
            if (const Start table = startTable(container, rest); table != Start::None) return table;
        }
        if (!indented_ && afterParagraph && (first == '=' || first == '-')) {
            const std::size_t end = rest.find_first_not_of(first);
            if (end == rest.npos || isBlank(rest.substr(end))) {
                closeUnmatched();
                takeReferences(*container);
                if (!container->text.empty()) {
                    container->type = BlockType::Heading;
                    container->level = first == '=' ? 1 : 2;
                    container->text = trimmed(container->text);
                    offset_ = line_.size();
                    return Start::Leaf;
                }
            }
        }
        if (!indented_ && isRule(rest)) {
            closeUnmatched();
            addChild(BlockType::Rule);
            offset_ = line_.size();
            return Start::Leaf;
        }
        if (canNest && (!indented_ || container->type == BlockType::List)) {
            if (const auto data = readMarker(*container)) {
                closeUnmatched();
                const bool same = tip_->type == BlockType::List && tip_->list.ordered == data->ordered && tip_->list.bullet == data->bullet
                    && tip_->list.delimiter == data->delimiter;
                if (!same) addChild(BlockType::List)->list = *data;
                addChild(BlockType::Item)->list = *data;
                return Start::Container;
            }
        }
        if (indented_ && tip_->type != BlockType::Paragraph && !blank_) {
            advance(4, true);
            closeUnmatched();
            addChild(BlockType::Code);
            return Start::Leaf;
        }
        return Start::None;
    }

    Start startTable(Block*& container, std::string_view rest) {
        std::vector<Align> columns = parseDelimiterRow(rest);
        if (columns.empty()) return Start::None;
        std::string_view text = container->text;
        text.remove_suffix(1);
        const std::size_t line = text.rfind('\n');
        const std::string header(line == text.npos ? text : text.substr(line + 1));
        if (splitRow(header).size() != columns.size() || (columns.size() == 1 && header.find('|') == header.npos)) return Start::None;
        closeUnmatched();
        container->text.resize(line == text.npos ? 0 : line + 1);
        Block* const paragraph = container;
        finalize(paragraph);
        Block* const table = addChild(BlockType::Table);
        table->columns = std::move(columns);
        table->rows.push_back(header);
        container = table;
        lastMatched_ = table;
        oldTip_ = table;
        offset_ = line_.size();
        return Start::Leaf;
    }

    static bool maybeSpecial(char letter) {
        return std::string_view("#`~*+_=<>-[|:").find(letter) != std::string_view::npos || detail::isDigit(letter);
    }

    void readLine(std::string_view line) {
        line_ = line;
        offset_ = column_ = 0;
        partialTab_ = false;
        Block* container = &document_;
        oldTip_ = tip_;
        std::size_t depth = 1;
        while (Block* const child = container->lastChild()) {
            if (!child->open) break;
            findNext();
            const Continue state = continueBlock(*child);
            if (state == Continue::LineDone) return;
            if (state == Continue::No) break;
            container = child;
            ++depth;
        }
        allClosed_ = container == oldTip_;
        lastMatched_ = container;
        bool leaf = container->type == BlockType::Code || container->type == BlockType::Html;
        bool tableStarted = false;
        while (!leaf) {
            findNext();
            if (!indented_ && (blank_ || !maybeSpecial(peek(nextOffset_)))) {
                advanceToNext();
                break;
            }
            const Start start = startBlock(container, depth < maxNesting);
            if (start == Start::None) {
                advanceToNext();
                break;
            }
            tableStarted = tip_->type == BlockType::Table && start == Start::Leaf;
            container = tip_;
            leaf = start == Start::Leaf;
            depth = nesting(container);
        }
        if (tableStarted) return;
        if (!allClosed_ && !blank_ && tip_ == oldTip_ && oldTip_ != lastMatched_ && tip_->type == BlockType::Paragraph) {
            addLine();
            return;
        }
        closeUnmatched();
        if (blank_ && container->lastChild()) container->lastChild()->lastLineBlank = true;
        const bool keepsBlank = container->type == BlockType::Quote || (container->type == BlockType::Code && container->fenced)
            || (container->type == BlockType::Item && container->children.empty() && container->startLine == lineNumber_);
        const bool lastBlank = blank_ && !keepsBlank;
        for (Block* block = container; block; block = block->parent) block->lastLineBlank = lastBlank;
        if (acceptsLines(*container)) {
            addLine();
            if (container->type == BlockType::Html && htmlBlockEnds(container->htmlKind, line_.substr(std::min(offset_, line_.size())))) finalize(container);
        } else if (offset_ < line_.size() && !blank_) {
            addChild(BlockType::Paragraph);
            advanceToNext();
            addLine();
        }
    }

    const MarkdownOptions& options_;
    Block document_;
    detail::MarkdownReferences references_;
    Block* tip_ = nullptr;
    Block* oldTip_ = nullptr;
    Block* lastMatched_ = nullptr;
    std::string_view line_;
    std::size_t lineNumber_ = 0;
    std::size_t offset_ = 0;
    std::size_t column_ = 0;
    std::size_t nextOffset_ = 0;
    std::size_t nextColumn_ = 0;
    std::size_t indent_ = 0;
    bool indented_ = false;
    bool blank_ = false;
    bool partialTab_ = false;
    bool allClosed_ = true;
};

std::string escaped(std::string_view text) {
    std::string result;
    result.reserve(text.size());
    for (const char letter : text) {
        if (letter == '&') result += "&amp;";
        else if (letter == '<') result += "&lt;";
        else if (letter == '>') result += "&gt;";
        else if (letter == '"') result += "&quot;";
        else result += letter;
    }
    return result;
}

std::string encodedUrl(std::string_view url) {
    constexpr std::string_view digits = "0123456789ABCDEF";
    std::string result;
    for (std::size_t position = 0; position < url.size(); ++position) {
        const char letter = url[position];
        const auto value = static_cast<unsigned char>(letter);
        const auto hexadecimal = [&](std::size_t index) {
            return index < url.size() && (detail::isDigit(url[index]) || (detail::lower(url[index]) >= 'a' && detail::lower(url[index]) <= 'f'));
        };
        const bool plain = detail::isAlnum(letter) || std::string_view(";/?:@&=+$,-_.!~*'()#").find(letter) != std::string_view::npos
            || (letter == '%' && hexadecimal(position + 1) && hexadecimal(position + 2));
        if (plain) result += letter;
        else result.append("%").append(1, digits[value >> 4]).append(1, digits[value & 15]);
    }
    return result;
}

class HtmlRenderer {
public:
    HtmlRenderer(const detail::MarkdownReferences& references, const MarkdownOptions& options) : references_(references), options_(options) {}

    std::string render(const Block& document) {
        for (const auto& child : document.children) {
            if (child->type == BlockType::Footnote) notes_.try_emplace(child->label, child.get());
        }
        renderChildren(document, false);
        renderNotes();
        return std::move(output_);
    }

    bool hasRawHtml() const { return hasRawHtml_; }

private:
    void line() {
        if (!output_.empty() && output_.back() != '\n') output_ += '\n';
    }

    void renderChildren(const Block& block, bool tight) {
        for (const auto& child : block.children) renderBlock(*child, tight);
    }

    void rawHtml(std::string_view html) {
        if (options_.rawHtml == RawHtml::Escape) {
            output_ += escaped(html);
        } else {
            output_ += html;
            hasRawHtml_ = true;
        }
    }

    void renderBlock(const Block& block, bool tight) {
        detail::checkStop(options_.stop);
        switch (block.type) {
        case BlockType::Document:
            renderChildren(block, false);
            break;
        case BlockType::Footnote:
            break;
        case BlockType::Quote:
            line();
            output_ += "<blockquote>\n";
            renderChildren(block, false);
            line();
            output_ += "</blockquote>\n";
            break;
        case BlockType::List: {
            line();
            const std::string name = block.list.ordered ? "ol" : "ul";
            output_ += "<" + name;
            if (block.list.ordered && block.list.start != 1) output_ += " start=\"" + std::to_string(block.list.start) + "\"";
            output_ += ">\n";
            for (const auto& item : block.children) {
                output_ += "<li>";
                const bool plain = item->children.empty() || (block.list.tight && item->children.front()->type == BlockType::Paragraph);
                if (!plain) output_ += '\n';
                itemStart_ = item->children.empty() ? nullptr : item->children.front().get();
                renderChildren(*item, block.list.tight);
                output_ += "</li>\n";
            }
            output_ += "</" + name + ">\n";
            break;
        }
        case BlockType::Item:
            renderChildren(block, tight);
            break;
        case BlockType::Paragraph: {
            if (!tight) {
                line();
                output_ += "<p>";
            }
            std::string_view text = trimmed(block.text);
            if (options_.taskLists && &block == itemStart_ && text.size() > 3 && text[0] == '[' && text[2] == ']' && isSpace(text[3])
                && (text[1] == ' ' || detail::lower(text[1]) == 'x')) {
                output_ += text[1] == ' ' ? "<input type=\"checkbox\" disabled=\"\"> " : "<input type=\"checkbox\" checked=\"\" disabled=\"\"> ";
                text = trimmed(text.substr(3));
            }
            renderInlines(text);
            if (!tight) output_ += "</p>\n";
            break;
        }
        case BlockType::Heading:
            line();
            output_ += "<h" + std::to_string(block.level) + ">";
            renderInlines(block.text);
            output_ += "</h" + std::to_string(block.level) + ">\n";
            break;
        case BlockType::Code: {
            line();
            output_ += "<pre><code";
            const std::string language = block.info.substr(0, block.info.find_first_of(" \t"));
            if (!language.empty()) output_ += " class=\"language-" + escaped(language) + "\"";
            output_ += ">" + escaped(block.text) + "</code></pre>\n";
            break;
        }
        case BlockType::Html:
            line();
            rawHtml(block.text);
            output_ += '\n';
            break;
        case BlockType::Rule:
            line();
            output_ += "<hr>\n";
            break;
        case BlockType::Table:
            renderTable(block);
            break;
        }
    }

    void renderTable(const Block& block) {
        line();
        output_ += "<table>\n<thead>\n";
        for (std::size_t index = 0; index < block.rows.size(); ++index) {
            std::vector<std::string> cells = splitRow(block.rows[index]);
            cells.resize(std::max<std::size_t>(cells.size(), 1));
            const std::string name = index ? "td" : "th";
            output_ += "<tr>\n";
            const std::size_t written = cells.size();
            for (std::size_t column = 0; column < block.columns.size(); ++column) {
                if (column >= written && ++paddedCells_ > maxPaddedCells) break;
                output_ += "<" + name;
                if (block.columns[column] == Align::Left) output_ += " align=\"left\"";
                if (block.columns[column] == Align::Center) output_ += " align=\"center\"";
                if (block.columns[column] == Align::Right) output_ += " align=\"right\"";
                output_ += ">";
                if (column < written) renderInlines(cells[column]);
                output_ += "</" + name + ">\n";
            }
            output_ += "</tr>\n";
            if (!index) output_ += block.rows.size() > 1 ? "</thead>\n<tbody>\n" : "</thead>\n";
        }
        output_ += block.rows.size() > 1 ? "</tbody>\n</table>\n" : "</table>\n";
    }

    void renderNotes() {
        if (used_.empty()) return;
        line();
        output_ += "<section class=\"footnotes\">\n<ol>\n";
        for (std::size_t index = 0; index < used_.size(); ++index) {
            const std::string number = std::to_string(index + 1);
            output_ += "<li id=\"fn-" + number + "\">\n";
            renderChildren(*notes_.at(used_[index]), false);
            std::string back;
            const std::size_t count = counts_[used_[index]];
            for (std::size_t reference = 1; reference <= count; ++reference) {
                back += " <a href=\"#fnref-" + number + (reference > 1 ? "-" + std::to_string(reference) : "") + "\">\xE2\x86\xA9</a>";
            }
            if (output_.ends_with("</p>\n")) output_.insert(output_.size() - 5, back);
            else output_ += back.substr(1) + "\n";
            output_ += "</li>\n";
        }
        output_ += "</ol>\n</section>\n";
    }

    bool linkAllowed(std::string_view url, bool image) const {
        if (options_.rawHtml == RawHtml::Keep) return true;
        if (image && !options_.externalImages && detail::isExternalUrl(url)) return false;
        return detail::isSafeLink(url) || (image && detail::startsWithNoCase(url, "data:image/"));
    }

    static std::string plainText(const Inline* root) {
        std::string result;
        const Inline* node = root;
        while (true) {
            if (node->kind == Inline::Kind::Text || node->kind == Inline::Kind::Code) result += node->text;
            if (node->kind == Inline::Kind::SoftBreak || node->kind == Inline::Kind::HardBreak) result += '\n';
            if (node->first) {
                node = node->first;
                continue;
            }
            while (node != root && !node->next) node = node->parent;
            if (node == root) return result;
            node = node->next;
        }
    }

    static std::string_view tagOf(Inline::Kind kind) {
        switch (kind) {
        case Inline::Kind::Emphasis: return "em";
        case Inline::Kind::Strong: return "strong";
        case Inline::Kind::Strike: return "del";
        case Inline::Kind::Link: return "a";
        default: return {};
        }
    }

    bool openInline(const Inline& node) {
        switch (node.kind) {
        case Inline::Kind::Root: return true;
        case Inline::Kind::Text: output_ += escaped(node.text); return false;
        case Inline::Kind::SoftBreak: output_ += '\n'; return false;
        case Inline::Kind::HardBreak: output_ += "<br>\n"; return false;
        case Inline::Kind::Code: output_.append("<code>").append(escaped(node.text)).append("</code>"); return false;
        case Inline::Kind::Html: rawHtml(node.text); return false;
        case Inline::Kind::Emphasis:
        case Inline::Kind::Strong:
        case Inline::Kind::Strike: output_.append("<").append(tagOf(node.kind)).append(">"); return true;
        case Inline::Kind::Link:
            output_ += "<a";
            if (linkAllowed(node.url, false)) output_ += " href=\"" + escaped(encodedUrl(node.url)) + "\"";
            if (!node.title.empty()) output_ += " title=\"" + escaped(node.title) + "\"";
            output_ += ">";
            return true;
        case Inline::Kind::Image:
            output_ += "<img";
            if (linkAllowed(node.url, true)) output_ += " src=\"" + escaped(encodedUrl(node.url)) + "\"";
            output_ += " alt=\"" + escaped(plainText(&node)) + "\"";
            if (!node.title.empty()) output_ += " title=\"" + escaped(node.title) + "\"";
            output_ += ">";
            return false;
        case Inline::Kind::Footnote: {
            const std::size_t count = ++counts_[node.text];
            if (count == 1) {
                used_.push_back(node.text);
                numbers_[node.text] = used_.size();
            }
            const std::string number = std::to_string(numbers_[node.text]);
            output_ += "<sup><a href=\"#fn-" + number + "\" id=\"fnref-" + number + (count > 1 ? "-" + std::to_string(count) : "") + "\">" + number + "</a></sup>";
            return false;
        }
        }
        return false;
    }

    void renderInlines(std::string_view text) {
        const detail::InlineTree tree = detail::parseInlines(text, references_, options_);
        const Inline* node = tree.root;
        while (true) {
            const bool inside = openInline(*node);
            if (inside && node->first) {
                node = node->first;
                continue;
            }
            if (inside) close(*node);
            while (node->parent && !node->next) {
                node = node->parent;
                close(*node);
            }
            if (!node->parent) return;
            node = node->next;
        }
    }

    void close(const Inline& node) {
        const std::string_view tag = tagOf(node.kind);
        if (!tag.empty()) output_.append("</").append(tag).append(">");
    }

    const detail::MarkdownReferences& references_;
    const MarkdownOptions& options_;
    std::string output_;
    std::map<std::string, const Block*> notes_;
    std::vector<std::string> used_;
    std::map<std::string, std::size_t> counts_;
    std::map<std::string, std::size_t> numbers_;
    std::size_t paddedCells_ = 0;
    const Block* itemStart_ = nullptr;
    bool hasRawHtml_ = false;
};

}

Result<std::string> markdownToHtml(std::string_view utf8, const MarkdownOptions& options) {
    return detail::guarded([&] {
        if (utf8.size() > options.maxBytes) detail::fail("too_large", std::to_string(options.maxBytes));
        std::string text = withLineEndings(utf8, LineEnding::Lf);
        if (text.starts_with("\xEF\xBB\xBF")) text.erase(0, 3);
        for (std::size_t mark = text.find('\0'); mark != text.npos; mark = text.find('\0', mark)) text.replace(mark, 1, "\xEF\xBF\xBD");
        BlockParser parser(options);
        parser.parse(text);
        HtmlRenderer renderer(parser.references(), options);
        std::string html = renderer.render(parser.document());
        if (options.rawHtml != RawHtml::Sanitize || !renderer.hasRawHtml()) return html;
        const HtmlNode tree = detail::need(parseHtml(html, {.fragment = true, .maxBytes = std::numeric_limits<std::size_t>::max(), .stop = options.stop}));
        return writeHtml(detail::need(sanitizeHtml(tree, {.externalResources = options.externalImages})).document);
    });
}

}
