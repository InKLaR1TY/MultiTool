#include "markdown_detail.h"

#include "detail.h"
#include "html_detail.h"

#include <algorithm>
#include <charconv>
#include <span>

namespace mt::formats {

namespace {

constexpr std::size_t maxQuoteDepth = 16;

using detail::isAlnum;
using detail::isAsciiPunctuation;
using detail::isSpace;
using detail::oneOf;

std::size_t longestRun(std::string_view text, char letter) {
    std::size_t longest = 0;
    std::size_t run = 0;
    for (const char current : text) {
        run = current == letter ? run + 1 : 0;
        longest = std::max(longest, run);
    }
    return longest;
}

std::string linkDestination(std::string_view url) {
    std::string clean;
    for (const char letter : url) {
        if (letter != '\n' && letter != '\r' && letter != '\t') clean += letter;
    }
    if (!clean.empty() && clean.find_first_of(" ()<>\\") == clean.npos) return clean;
    std::string result = "<";
    for (const char letter : clean) {
        if (letter == '<' || letter == '>' || letter == '\\') result += '\\';
        result += letter;
    }
    return result + '>';
}

std::string titlePart(const HtmlNode& node) {
    const auto title = node.attribute("title");
    if (!title || title->empty()) return {};
    std::string result = " \"";
    for (const char letter : detail::collapseSpaces(*title)) {
        if (letter == '"' || letter == '\\') result += '\\';
        result += letter;
    }
    return result + '"';
}

std::string protectLineStart(std::string_view line) {
    std::size_t digits = 0;
    while (digits < line.size() && detail::isDigit(line[digits])) ++digits;
    const auto ends = [&](std::size_t position) { return position >= line.size() || isSpace(line[position]); };
    if (digits && digits <= 9 && digits < line.size() && (line[digits] == '.' || line[digits] == ')') && ends(digits + 1)) {
        return std::string(line.substr(0, digits)).append("\\").append(line.substr(digits));
    }
    if (line.empty()) return {};
    const std::size_t hashes = std::min(line.find_first_not_of('#'), line.size());
    const bool special = line[0] == '>' || (hashes && ends(hashes)) || ((line[0] == '-' || line[0] == '+') && ends(1)) || line.starts_with("~~~")
        || ((line[0] == '=' || line[0] == '-' || line[0] == ':' || line[0] == '|') && line.find_first_not_of("=-:| ") == line.npos);
    return special ? "\\" + std::string(line) : std::string(line);
}

template<class Change>
std::string changeLines(std::string_view text, Change change) {
    std::string result;
    for (std::size_t position = 0; position <= text.size();) {
        const std::size_t end = std::min(text.find('\n', position), text.size());
        if (position) result += '\n';
        result += change(text.substr(position, end - position), position == 0);
        position = end + 1;
    }
    return result;
}

std::string indented(std::string_view text, std::string_view first, std::string_view rest) {
    return changeLines(text, [&](std::string_view line, bool isFirst) {
        if (isFirst) return std::string(first).append(line);
        return line.empty() ? std::string{} : std::string(rest).append(line);
    });
}

class InlineWriter {
public:
    explicit InlineWriter(bool table) : table_(table) {}

    void visit(const HtmlNode& node, char following = ' ') {
        if (node.kind == HtmlNode::Kind::Text) {
            text(node.text);
            return;
        }
        if (node.is("input")) {
            const auto type = node.attribute("type");
            if (type && *type == "checkbox") {
                raw(node.attribute("checked") ? "[x]" : "[ ]");
                space_ = true;
            }
            return;
        }
        if (detail::isHidden(node)) return;
        if (node.is("br")) {
            space_ = false;
            if (!output_.empty()) output_ += table_ ? "<br>" : "\\\n";
            return;
        }
        if (node.is("img")) {
            const auto source = node.attribute("src");
            if (!source || source->empty()) return;
            raw("![" + escape(detail::collapseSpaces(node.attribute("alt").value_or(""))) + "](" + cell(linkDestination(*source) + titlePart(node)) + ")");
            return;
        }
        if (oneOf(node.name, {"code", "kbd", "samp", "tt"})) {
            code(node.textContent());
            return;
        }
        if (oneOf(node.name, {"b", "strong"})) {
            wrap(node, "**", "strong", following);
        } else if (oneOf(node.name, {"i", "em", "cite", "dfn", "var"})) {
            wrap(node, "*", "em", following);
        } else if (oneOf(node.name, {"s", "del", "strike"})) {
            wrap(node, "~~", "del", following);
        } else if (oneOf(node.name, {"sub", "sup"})) {
            if (footnote(node)) return;
            wrap(node, {}, node.name, following);
        } else if (node.is("a")) {
            link(node);
        } else if (node.is("q")) {
            raw("\"");
            children(node, '"');
            space_ = false;
            output_ += '"';
        } else {
            const bool block = detail::isBlockElement(node.name);
            space_ = space_ || block;
            children(node, following);
            space_ = space_ || block;
        }
    }

    void children(const HtmlNode& node, char following = ' ') {
        for (std::size_t index = 0; index < node.children.size(); ++index) {
            char next = following;
            if (index + 1 < node.children.size()) {
                const HtmlNode& sibling = node.children[index + 1];
                next = sibling.kind == HtmlNode::Kind::Text && !sibling.text.empty() ? sibling.text[0] : ' ';
            }
            visit(node.children[index], next);
        }
    }

    void strong(const HtmlNode& node) {
        wrap(node, "**", "strong", ' ');
    }

    std::string finish() {
        while (output_.ends_with("\\\n")) output_.resize(output_.size() - 2);
        return std::move(output_);
    }

private:
    std::string cell(std::string text) const {
        if (!table_ || text.find('|') == text.npos) return text;
        std::string result;
        for (const char letter : text) {
            if (letter == '|') result += '\\';
            result += letter;
        }
        return result;
    }

    void flushSpace() {
        if (space_ && !output_.empty() && !output_.ends_with('\n')) output_ += ' ';
        space_ = false;
    }

    void raw(std::string_view text) {
        flushSpace();
        output_ += text;
    }

    std::string escape(std::string_view text) const {
        std::string result;
        for (std::size_t position = 0; position < text.size(); ++position) {
            const char letter = text[position];
            const char previous = position ? text[position - 1] : ' ';
            const char next = position + 1 < text.size() ? text[position + 1] : ' ';
            bool needed = letter == '*' || letter == '`' || letter == '[' || letter == ']' || letter == '<';
            if (letter == '_') needed = !isWord(previous) || !isWord(next);
            if (letter == '\\') needed = isAsciiPunctuation(next) || next == ' ';
            if (letter == '~') needed = previous == '~' || next == '~' || !isWord(previous) || !isWord(next);
            if (letter == '&') needed = detail::isAlpha(next) || next == '#';
            if (letter == '|') needed = table_;
            if (needed) result += '\\';
            result += letter;
        }
        return result;
    }

    static bool isWord(char letter) {
        return isAlnum(letter) || static_cast<unsigned char>(letter) >= 0x80;
    }

    void text(std::string_view value) {
        for (std::size_t position = 0; position < value.size();) {
            if (isSpace(value[position])) {
                space_ = true;
                ++position;
                continue;
            }
            std::size_t end = position;
            while (end < value.size() && !isSpace(value[end])) ++end;
            flushSpace();
            const std::string_view word = value.substr(position, end - position);
            const bool address = word.find("://") != word.npos && word.find_first_of("*<>`[]\\|") == word.npos;
            output_ += address ? std::string(word) : escape(word);
            position = end;
        }
    }

    void code(std::string_view value) {
        std::string content = detail::collapseSpaces(value);
        if (content.empty()) return;
        const std::size_t run = longestRun(content, '`');
        const std::string fence(run + 1, '`');
        if (run && (content.front() == '`' || content.back() == '`')) content = " " + content + " ";
        raw(fence + cell(std::move(content)) + fence);
    }

    void wrap(const HtmlNode& node, std::string_view mark, std::string_view tag, char following) {
        InlineWriter inner(table_);
        inner.children(node);
        const bool spaceAfter = inner.space_;
        const std::string content = inner.finish();
        const std::string raw = node.textContent();
        if (content.empty()) {
            space_ = space_ || !raw.empty();
            return;
        }
        if (!raw.empty() && isSpace(raw.front())) space_ = true;
        flushSpace();
        const char before = output_.empty() ? ' ' : output_.back();
        const char after = spaceAfter ? ' ' : following;
        const bool broken = (isWord(before) && isAsciiPunctuation(content.front())) || (isWord(after) && isAsciiPunctuation(content.back()));
        if (mark.empty() || broken || closedAt_ == output_.size()) {
            output_.append("<").append(tag).append(">").append(content).append("</").append(tag).append(">");
        } else {
            output_.append(mark).append(content).append(mark);
            closedAt_ = output_.size();
        }
        space_ = spaceAfter;
    }

    void link(const HtmlNode& node) {
        const auto target = node.attribute("href");
        InlineWriter inner(table_);
        inner.children(node);
        const bool spaceAfter = inner.space_;
        const std::string content = inner.finish();
        const std::string text = node.textContent();
        if (!text.empty() && isSpace(text.front())) space_ = true;
        if (content.empty()) return;
        flushSpace();
        if (output_.ends_with('!')) output_.insert(output_.size() - 1, "\\");
        const bool simple = target && target->find("://") != target->npos && target->find_first_of(" \n\t<>|") == target->npos;
        if (!target || target->empty()) output_ += content;
        else if (simple && text == *target) output_.append("<").append(*target).append(">");
        else output_.append("[").append(content).append("](").append(cell(linkDestination(*target) + titlePart(node))).append(")");
        space_ = spaceAfter;
    }

    bool footnote(const HtmlNode& node) {
        if (!node.is("sup") || node.children.size() != 1 || !node.children[0].is("a")) return false;
        const auto id = node.children[0].attribute("id");
        const auto target = node.children[0].attribute("href");
        if (!id || !id->starts_with("fnref-") || !target || !target->starts_with("#fn-")) return false;
        raw("[^" + std::string(target->substr(4)) + "]");
        return true;
    }

    bool table_;
    std::string output_;
    bool space_ = false;
    std::size_t closedAt_ = std::string::npos;
};

class BlockWriter {
public:
    std::string write(const HtmlNode& node) {
        std::string result = join(blocks(node), false);
        if (!result.empty()) result += '\n';
        return result;
    }

private:
    struct Part {
        std::string text;
        char list = 0;
        bool inlineText = false;
    };

    using Parts = std::vector<Part>;

    static std::string join(const Parts& parts, bool tight) {
        std::string result;
        for (std::size_t index = 0; index < parts.size(); ++index) {
            if (index) result += tight && (parts[index].list || parts[index - 1].list) ? "\n" : "\n\n";
            result += parts[index].text;
        }
        return result;
    }

    static bool containsBlock(const HtmlNode& node) {
        return std::any_of(node.children.begin(), node.children.end(), [](const HtmlNode& child) {
            return child.kind == HtmlNode::Kind::Element && (detail::isBlockElement(child.name) || (!detail::isHidden(child) && containsBlock(child)));
        });
    }

    static void addParagraph(Parts& parts, InlineWriter& writer, bool marksInline) {
        const std::string text = writer.finish();
        writer = InlineWriter(false);
        if (text.empty()) return;
        parts.push_back({changeLines(text, [](std::string_view line, bool) { return protectLineStart(line); }), 0, marksInline});
    }

    Parts blocks(const HtmlNode& node) {
        return blocks(std::span<const HtmlNode>(node.children));
    }

    Parts blocks(std::span<const HtmlNode> children) {
        Parts parts;
        InlineWriter pending(false);
        collect(children, parts, pending);
        addParagraph(parts, pending, true);
        return parts;
    }

    void collect(std::span<const HtmlNode> children, Parts& parts, InlineWriter& pending) {
        for (std::size_t index = 0; index < children.size(); ++index) {
            const HtmlNode& child = children[index];
            const bool block = child.kind == HtmlNode::Kind::Element && (detail::isBlockElement(child.name) || containsBlock(child));
            if (!block) {
                char next = ' ';
                if (index + 1 < children.size() && children[index + 1].kind == HtmlNode::Kind::Text && !children[index + 1].text.empty()) {
                    next = children[index + 1].text[0];
                }
                pending.visit(child, next);
                continue;
            }
            if (detail::isHidden(child)) continue;
            addParagraph(parts, pending, true);
            writeBlock(child, parts, pending);
        }
    }

    void writeBlock(const HtmlNode& node, Parts& parts, InlineWriter& pending) {
        if (detail::isHeading(node.name)) {
            InlineWriter writer(true);
            writer.children(node);
            const std::string written = writer.finish();
            std::string text;
            for (std::size_t position = 0; position < written.size();) {
                if (written.compare(position, 4, "<br>") == 0) {
                    text += ' ';
                    position += 4;
                } else {
                    text += written[position++];
                }
            }
            if (text.ends_with('#')) text.insert(text.size() - 1, "\\");
            if (!text.empty()) parts.push_back({std::string(static_cast<std::size_t>(node.name[1] - '0'), '#') + " " + text});
        } else if (node.is("hr")) {
            parts.push_back({"---"});
        } else if (oneOf(node.name, {"pre", "listing", "xmp", "plaintext"})) {
            parts.push_back({codeBlock(node)});
        } else if (node.is("blockquote") && quoteDepth_ < maxQuoteDepth) {
            ++quoteDepth_;
            const std::string inner = join(blocks(node), false);
            --quoteDepth_;
            if (!inner.empty()) parts.push_back({changeLines(inner, [](std::string_view line, bool) { return line.empty() ? std::string(">") : "> " + std::string(line); })});
        } else if (oneOf(node.name, {"ul", "ol", "menu", "dir"})) {
            writeList(node, parts);
        } else if (node.is("table")) {
            writeTable(node, parts);
        } else if (node.is("section") && node.attribute("class").value_or("") == "footnotes") {
            writeNotes(node, parts);
        } else if (node.is("dt")) {
            InlineWriter writer(false);
            writer.strong(node);
            addParagraph(parts, writer, false);
        } else {
            collect(node.children, parts, pending);
            addParagraph(parts, pending, false);
        }
    }

    static std::string codeBlock(const HtmlNode& node) {
        std::string code = node.textContent();
        if (code.ends_with('\n')) code.pop_back();
        std::string language;
        const HtmlNode* inner = node.find("code");
        for (const HtmlNode* source : {&node, inner}) {
            if (!source) continue;
            const std::string classes(source->attribute("class").value_or(""));
            const std::size_t mark = classes.find("language-");
            if (mark != classes.npos) language = classes.substr(mark + 9, classes.find(' ', mark) - mark - 9);
        }
        if (language.find('`') != language.npos) language.clear();
        const std::string fence(std::max<std::size_t>(3, longestRun(code, '`') + 1), '`');
        return fence + language + "\n" + code + (code.empty() ? "" : "\n") + fence;
    }

    void writeList(const HtmlNode& node, Parts& parts) {
        const bool ordered = node.is("ol");
        const char previous = parts.empty() ? '\0' : parts.back().list;
        const char mark = ordered ? (previous == '.' ? ')' : '.') : previous == '-' ? '*' : '-';
        long long number = 1;
        if (const auto start = node.attribute("start")) std::from_chars(start->data(), start->data() + start->size(), number);
        if (number < 0 || number > 999999999) number = 1;
        std::vector<std::string> items;
        bool tight = true;
        const auto addItem = [&](std::span<const HtmlNode> item) {
            const Parts inner = blocks(item);
            const std::string marker = ordered ? std::to_string(number++) + mark : std::string(1, mark);
            const bool itemTight = std::all_of(inner.begin(), inner.end(), [](const Part& part) { return part.inlineText || part.list; })
                && std::count_if(inner.begin(), inner.end(), [](const Part& part) { return part.inlineText; }) <= 1;
            tight = tight && itemTight;
            const std::string content = join(inner, itemTight);
            if (!content.empty()) items.push_back(indented(content, marker + " ", std::string(marker.size() + 1, ' ')));
        };
        for (const HtmlNode& child : node.children) {
            if (child.kind != HtmlNode::Kind::Element || (detail::isHidden(child))) continue;
            addItem(child.is("li") ? std::span<const HtmlNode>(child.children) : std::span<const HtmlNode>(&child, 1));
        }
        if (items.empty()) return;
        std::string result;
        for (std::size_t index = 0; index < items.size(); ++index) {
            if (index) result += tight ? "\n" : "\n\n";
            result += items[index];
        }
        parts.push_back({std::move(result), mark});
    }

    static void collectRows(const HtmlNode& node, std::vector<const HtmlNode*>& rows) {
        for (const HtmlNode& child : node.children) {
            if (child.is("tr")) rows.push_back(&child);
            else if (child.is("tbody") || child.is("thead") || child.is("tfoot")) collectRows(child, rows);
        }
    }

    static std::string alignment(const HtmlNode& cell) {
        std::string value(cell.attribute("align").value_or(""));
        if (value.empty()) {
            const std::string style(cell.attribute("style").value_or(""));
            const std::size_t mark = style.find("text-align");
            if (mark != style.npos) value = style.substr(mark, style.find(';', mark) - mark);
        }
        if (value.find("center") != value.npos) return ":---:";
        if (value.find("right") != value.npos) return "---:";
        return value.find("left") != value.npos ? ":---" : "---";
    }

    void writeTable(const HtmlNode& node, Parts& parts) {
        std::vector<const HtmlNode*> rows;
        collectRows(node, rows);
        std::vector<std::vector<const HtmlNode*>> grid;
        std::size_t width = 0;
        bool nested = false;
        std::vector<int> held;
        const auto span = [](const HtmlNode& cell, std::string_view name) {
            int value = 1;
            const auto text = cell.attribute(name).value_or("1");
            std::from_chars(text.data(), text.data() + text.size(), value);
            return std::clamp(value, 1, 100);
        };
        for (const HtmlNode* row : rows) {
            std::vector<const HtmlNode*> cells;
            const auto skip = [&] {
                while (cells.size() < held.size() && held[cells.size()] > 0) {
                    --held[cells.size()];
                    cells.push_back(nullptr);
                }
            };
            for (const HtmlNode& cell : row->children) {
                if ((!cell.is("td") && !cell.is("th")) || detail::isHidden(cell)) continue;
                skip();
                const int columns = span(cell, "colspan"), down = span(cell, "rowspan");
                for (int column = 0; column < columns && cells.size() < 1000; ++column) {
                    if (held.size() <= cells.size()) held.resize(cells.size() + 1);
                    held[cells.size()] = down - 1;
                    cells.push_back(column ? nullptr : &cell);
                }
            }
            skip();
            nested = nested || row->find("table") != nullptr;
            width = std::max(width, cells.size());
            if (!cells.empty()) grid.push_back(std::move(cells));
        }
        const auto caption = std::find_if(node.children.begin(), node.children.end(), [](const HtmlNode& child) { return child.is("caption"); });
        if (caption != node.children.end() && !nested) {
            InlineWriter writer(false);
            writer.children(*caption);
            addParagraph(parts, writer, false);
        }
        if (nested || (width == 1 && grid.size() == 1)) {
            for (const auto& row : grid) {
                for (const HtmlNode* cell : row) {
                    if (!cell) continue;
                    for (Part& part : blocks(*cell)) {
                        part.inlineText = false;
                        parts.push_back(std::move(part));
                    }
                }
            }
            return;
        }
        if (grid.empty()) return;
        std::string result;
        for (std::size_t index = 0; index < grid.size(); ++index) {
            if (index) result += '\n';
            result += '|';
            for (std::size_t column = 0; column < width; ++column) {
                if (column >= grid[index].size() && index) break;
                InlineWriter writer(true);
                if (column < grid[index].size() && grid[index][column]) writer.children(*grid[index][column]);
                result += " " + writer.finish() + " |";
            }
            if (index) continue;
            result += "\n|";
            for (std::size_t column = 0; column < width; ++column) {
                result += " " + (column < grid[index].size() && grid[index][column] ? alignment(*grid[index][column]) : std::string("---")) + " |";
            }
        }
        parts.push_back({std::move(result)});
    }

    void writeNotes(const HtmlNode& node, Parts& parts) {
        const HtmlNode* list = node.find("ol");
        if (!list) return;
        for (const HtmlNode& item : list->children) {
            const auto id = item.attribute("id");
            if (!item.is("li") || !id || !id->starts_with("fn-")) continue;
            HtmlNode copy = item;
            removeBackLinks(copy);
            parts.push_back({indented(join(blocks(copy), false), "[^" + std::string(id->substr(3)) + "]: ", "    ")});
        }
    }

    static void removeBackLinks(HtmlNode& node) {
        std::erase_if(node.children, [](const HtmlNode& child) {
            return child.is("a") && child.attribute("href").value_or("").starts_with("#fnref-");
        });
        for (HtmlNode& child : node.children) removeBackLinks(child);
    }

    std::size_t quoteDepth_ = 0;
};

}

std::string htmlToMarkdown(const HtmlNode& node) {
    return BlockWriter().write(node);
}

Result<std::string> htmlToMarkdown(std::string_view html, const ToMarkdownOptions& options) {
    return detail::guarded([&] {
        const HtmlNode tree = detail::need(parseHtml(html, {.maxBytes = options.maxBytes, .stop = options.stop}));
        return htmlToMarkdown(tree);
    });
}

}
