#include "html_detail.h"

#include "detail.h"

#include <algorithm>
#include <charconv>

namespace mt::formats {

namespace {

using detail::oneOf;

class TextWriter {
public:
    explicit TextWriter(const HtmlTextOptions& options) : options_(options) {}

    std::string write(const HtmlNode& node) {
        visit(node);
        while (!output_.empty() && (output_.back() == ' ' || output_.back() == '\n')) output_.pop_back();
        if (!output_.empty()) output_ += '\n';
        return std::move(output_);
    }

private:
    void beginLine() {
        if (output_.empty()) breaks_ = 0;
        if (breaks_) {
            while (!output_.empty() && output_.back() == ' ') output_.pop_back();
            output_.append(breaks_, '\n');
            breaks_ = 0;
            lineEmpty_ = true;
        }
        if (lineEmpty_) {
            output_ += indent_;
            if (!marker_.empty()) {
                output_ += marker_;
                indent_.append(markerWidth_, ' ');
                marker_.clear();
            }
        }
        lineEmpty_ = false;
    }

    void breakLine(std::size_t count) {
        space_ = false;
        breaks_ = std::max(breaks_, count);
    }

    void addText(std::string_view text) {
        if (preformatted_) {
            for (const char letter : text) {
                if (letter == '\n') {
                    if (breaks_) beginLine();
                    output_ += '\n';
                    lineEmpty_ = true;
                } else {
                    beginLine();
                    output_ += letter;
                }
            }
            return;
        }
        for (std::size_t position = 0; position < text.size();) {
            if (detail::isSpace(text[position])) {
                space_ = true;
                ++position;
                continue;
            }
            std::size_t end = position;
            while (end < text.size() && !detail::isSpace(text[end])) ++end;
            const bool separated = space_ && !lineEmpty_ && !breaks_ && !output_.empty();
            beginLine();
            if (separated) output_ += ' ';
            space_ = false;
            for (; position < end; ++position) {
                if (text[position] == '\xC2' && position + 1 < end && text[position + 1] == '\xA0') {
                    output_ += ' ';
                    ++position;
                } else {
                    output_ += text[position];
                }
            }
        }
    }

    void visitChildren(const HtmlNode& node) {
        for (const HtmlNode& child : node.children) visit(child);
    }

    void visitList(const HtmlNode& node) {
        const bool ordered = node.name == "ol";
        long long number = 1;
        const auto readNumber = [](std::string_view text, long long& value) {
            std::from_chars(text.data(), text.data() + text.size(), value);
        };
        if (const auto start = node.attribute("start")) readNumber(*start, number);
        breakLine(2);
        if (listDepth_) breaks_ = 1;
        ++listDepth_;
        for (const HtmlNode& child : node.children) {
            if (!child.is("li")) {
                visit(child);
                continue;
            }
            if (detail::isHidden(child)) continue;
            if (const auto value = child.attribute("value")) readNumber(*value, number);
            breakLine(1);
            const std::string outerIndent = indent_;
            marker_ = ordered ? std::to_string(number++) + ". " : options_.bullet;
            markerWidth_ = marker_.size();
            visitChildren(child);
            marker_.clear();
            indent_ = outerIndent;
            breakLine(1);
            breaks_ = 1;
        }
        --listDepth_;
        breakLine(listDepth_ ? 1 : 2);
    }

    static void collectRows(const HtmlNode& node, std::vector<const HtmlNode*>& rows) {
        for (const HtmlNode& child : node.children) {
            if (child.is("tr")) rows.push_back(&child);
            else if (child.is("tbody") || child.is("thead") || child.is("tfoot")) collectRows(child, rows);
        }
    }

    void visitTable(const HtmlNode& node) {
        breakLine(2);
        const auto caption = std::find_if(node.children.begin(), node.children.end(), [](const HtmlNode& child) { return child.is("caption"); });
        if (caption != node.children.end() && !detail::isHidden(*caption)) {
            visitChildren(*caption);
            breakLine(1);
        }
        std::vector<const HtmlNode*> rows;
        collectRows(node, rows);
        std::size_t widest = 0;
        for (const HtmlNode* row : rows) {
            widest = std::max(widest, static_cast<std::size_t>(std::count_if(row->children.begin(), row->children.end(),
                [](const HtmlNode& cell) { return cell.is("td") || cell.is("th"); })));
        }
        const bool layout = widest <= 1 || std::any_of(rows.begin(), rows.end(), [](const HtmlNode* row) { return row->find("table") != nullptr; });
        for (const HtmlNode* row : rows) {
            if (detail::isHidden(*row)) continue;
            bool first = true;
            std::string line;
            for (const HtmlNode& cell : row->children) {
                if ((!cell.is("td") && !cell.is("th")) || detail::isHidden(cell)) continue;
                if (layout) {
                    breakLine(1);
                    visitChildren(cell);
                    continue;
                }
                if (!first) line += options_.cellSeparator;
                first = false;
                line += detail::collapseSpaces(TextWriter(options_).write({HtmlNode::Kind::Document, {}, {}, {}, cell.children}));
            }
            if (!layout) {
                breakLine(1);
                beginLine();
                output_ += line;
            }
            breakLine(1);
        }
        breakLine(2);
    }

    void visit(const HtmlNode& node) {
        if (node.kind == HtmlNode::Kind::Text) {
            addText(node.text);
            return;
        }
        if (detail::isHidden(node)) return;
        if (node.kind == HtmlNode::Kind::Document) {
            visitChildren(node);
            return;
        }
        if (node.is("br")) {
            if (!breaks_) beginLine();
            space_ = false;
            ++breaks_;
        } else if (node.is("hr")) {
            breakLine(2);
        } else if (node.is("img")) {
            const auto description = node.attribute("alt");
            if (options_.imageDescriptions && description && !description->empty()) addText("[" + std::string(*description) + "]");
        } else if (oneOf(node.name, {"ul", "ol", "menu", "dir"})) {
            visitList(node);
        } else if (node.is("table")) {
            visitTable(node);
        } else if (oneOf(node.name, {"pre", "listing", "xmp", "plaintext"})) {
            breakLine(2);
            const bool outer = std::exchange(preformatted_, true);
            visitChildren(node);
            preformatted_ = outer;
            while (!output_.empty() && output_.back() == '\n') output_.pop_back();
            lineEmpty_ = false;
            breakLine(2);
        } else if (node.is("q")) {
            addText("\"");
            visitChildren(node);
            space_ = false;
            addText("\"");
        } else if (detail::isBlockElement(node.name)) {
            const bool paragraph = detail::isHeading(node.name) || oneOf(node.name, {"p", "blockquote", "figure", "dl", "fieldset"});
            const std::size_t gap = paragraph ? 2 : 1;
            if (marker_.empty()) breakLine(gap);
            visitChildren(node);
            breakLine(gap);
        } else {
            visitChildren(node);
            const auto target = node.is("a") ? node.attribute("href") : std::nullopt;
            if (options_.linkTargets && target && !target->starts_with('#') && node.textContent() != *target) addText(" (" + std::string(*target) + ")");
        }
    }

    const HtmlTextOptions& options_;
    std::string output_;
    std::string indent_;
    std::string marker_;
    std::size_t markerWidth_ = 0;
    std::size_t breaks_ = 0;
    std::size_t listDepth_ = 0;
    bool space_ = false;
    bool lineEmpty_ = true;
    bool preformatted_ = false;
};

}

std::string htmlToText(const HtmlNode& node, const HtmlTextOptions& options) {
    return TextWriter(options).write(node);
}

}
