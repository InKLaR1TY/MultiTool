#include "write.h"

#include "formats/html.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <map>

namespace mt::documents {
namespace {

using formats::escapeHtml;

std::string css(std::uint32_t color) {
    return std::format("#{:06x}", color & 0xFFFFFF);
}

std::string points(double amount) {
    return std::format("{:.4g}pt", amount);
}

std::string fontName(std::string_view font) {
    std::string name;
    for (const char letter : font) if (std::string_view("\"'\\;<>{}\n\r").find(letter) == std::string_view::npos) name += letter;
    return name;
}

std::string base64(formats::ByteView bytes) {
    static constexpr char digits[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string text;
    text.reserve((bytes.size() + 2) / 3 * 4);
    for (std::size_t at = 0; at < bytes.size(); at += 3) {
        const std::uint32_t group = bytes[at] << 16 | (at + 1 < bytes.size() ? bytes[at + 1] << 8 : 0) | (at + 2 < bytes.size() ? bytes[at + 2] : 0);
        text += digits[group >> 18];
        text += digits[group >> 12 & 63];
        text += at + 1 < bytes.size() ? digits[group >> 6 & 63] : '=';
        text += at + 2 < bytes.size() ? digits[group & 63] : '=';
    }
    return text;
}

std::string extension(std::string_view type) {
    return type == "image/svg+xml" ? "svg" : type == "image/jpeg" ? "jpg" : std::string(type.substr(type.find('/') + 1));
}

std::string anchor(std::string_view name) {
    std::string id = "a-";
    for (const char letter : name) id += letter == ' ' || letter == '"' ? '_' : letter;
    return escapeHtml(id);
}

std::string address(const std::string& link) {
    return link.starts_with('#') ? "#" + anchor(std::string_view(link).substr(1)) : escapeHtml(link);
}

class Styled {
public:
    Styled(const Document& document, bool embed) : document_(document), embed_(embed), base_(document.text) {}

    PageMarkup write() {
        std::string body;
        blocks(body, document_.blocks);
        notes(body);
        std::string html = "<!doctype html>\n<html";
        if (!document_.language.empty()) html += " lang=\"" + escapeHtml(document_.language) + "\"";
        html += "><head><meta charset=\"utf-8\"><title>" + escapeHtml(document_.title) + "</title><style>\n" + sheet() + "</style></head><body>\n";
        result_.html = html + body + "</body></html>\n";
        return std::move(result_);
    }

private:
    std::string styleClass(const std::string& rules, char prefix) {
        if (rules.empty()) return {};
        const auto [found, added] = classes_.try_emplace(rules, prefix + std::to_string(classes_.size() + 1));
        return " class=\"" + found->second + "\"";
    }

    std::string sheet() const {
        const auto& page = document_.page;
        std::string text = std::format("@page{{size:{} {};margin:{} {} {} {};{}{}}}\n", points(page.widthPt), points(page.heightPt),
            points(page.topPt), points(page.rightPt), points(page.bottomPt), points(page.leftPt), margin(document_.header, true), margin(document_.footer, false));
        if (page.ownFirst || page.firstNumber) {
            text += "@page:first{";
            if (page.firstNumber) text += std::format("counter-reset:page {};", *page.firstNumber);
            if (page.ownFirst) {
                for (const auto place : {"top-left", "top-center", "top-right", "bottom-left", "bottom-center", "bottom-right"}) text += std::format("@{}{{content:none}}", place);
                text += margin(document_.firstHeader, true) + margin(document_.firstFooter, false);
            }
            text += "}\n";
        }
        text += "body{margin:0;" + textRules(document_.text, {}) + std::format("line-height:{};overflow-wrap:break-word", lineHeight(document_.text.font)) + (document_.hyphenation ? ";hyphens:auto" : "") + "}\n"
            "@media screen{body{max-width:" + points(page.widthPt - page.leftPt - page.rightPt) + ";margin:24pt auto;padding:0 12pt}}\n"
            "p,h1,h2,h3,h4,h5,h6{margin:0;font-size:inherit;font-weight:inherit;white-space:pre-wrap;tab-size:36pt;orphans:2;widows:2}\n"
            "h1,h2,h3,h4,h5,h6{break-after:avoid}table{border-collapse:collapse;table-layout:fixed;max-width:100%}td{vertical-align:top}\n"
            "thead{display:table-header-group}tr{break-inside:avoid}img{max-width:100%;vertical-align:baseline}a{color:inherit}\n"
            ".m{display:inline-block;text-indent:0;white-space:pre}.b{break-after:page;height:0}.l{display:flex}.l i{flex:1;border-bottom:1pt dotted;margin:0 3pt 3pt}\n"
            "math{padding:2pt 0}math[display=block]{padding:4pt 0}mtd{padding:.5ex .6em}mtd:first-child{padding-left:0}mtd:last-child{padding-right:0}\n"
            "pre{white-space:pre-wrap;margin:0;font-family:Consolas,monospace}.n{border-top:.5pt solid;margin-top:12pt;padding-top:6pt;font-size:.85em}\n";
        for (const auto& [rules, name] : classes_) text += "." + name + "{" + rules + "}\n";
        return text;
    }

    static double lineHeight(std::string_view font) {
        static const std::map<std::string_view, double> known{{"Times New Roman", 1.149}, {"Arial", 1.149}, {"Calibri", 1.2207}, {"Cambria", 1.172},
            {"Courier New", 1.133}, {"Consolas", 1.17}, {"Segoe UI", 1.33}, {"Verdana", 1.215}, {"Tahoma", 1.207}, {"Georgia", 1.136}, {"Aptos", 1.28}};
        const auto found = known.find(font);
        return found == known.end() ? 1.17 : found->second;
    }

    std::string margin(const std::vector<Block>& blocks, bool top) const {
        const std::string_view side = top ? "top" : "bottom";
        const TextStyle* look = nullptr;
        std::array<std::string, 3> parts;
        for (const auto& block : blocks) {
            std::size_t place = block.align == Align::Center ? 1 : block.align == Align::End ? 2 : 0;
            for (const auto& part : block.content) {
                if (!look && part.kind != Inline::Kind::Anchor && !(part.kind == Inline::Kind::Text && part.text.empty())) look = &part.style;
                if (part.kind == Inline::Kind::PageNumber) parts[place] += " counter(page)";
                if (part.kind == Inline::Kind::PageCount) parts[place] += " counter(pages)";
                if (part.kind != Inline::Kind::Text) continue;
                std::string text;
                const auto flush = [&] {
                    if (!text.empty()) parts[place] += " \"" + text + "\"";
                    text.clear();
                };
                for (const char letter : part.text) {
                    if (letter == '\t') {
                        flush();
                        place = std::min<std::size_t>(place + 1, 2);
                    } else if (letter == '"' || letter == '\\' || letter == '<') text += std::format("\\{:x} ", static_cast<int>(letter));
                    else if (static_cast<unsigned char>(letter) >= 0x20) text += letter;
                }
                flush();
            }
            if (!parts[place].empty() && &block != &blocks.back()) parts[place] += " \"\\a \"";
        }
        std::string rules;
        constexpr std::array<std::string_view, 3> places{"left", "center", "right"};
        for (std::size_t at = 0; at < 3; ++at) {
            if (!parts[at].empty()) rules += std::format("@{}-{}{{content:{};white-space:pre-line;vertical-align:{};padding-{}:{};{}}}", side, places[at], parts[at], side, side,
                points(top ? document_.page.headerPt : document_.page.footerPt), textRules(look ? *look : document_.text, {}));
        }
        return rules;
    }

    static std::string textRules(const TextStyle& style, const TextStyle& base) {
        std::string rules;
        if (style.font != base.font && !style.font.empty()) rules += "font-family:\"" + fontName(style.font) + "\";";
        if (style.sizePt != base.sizePt && style.sizePt > 0) rules += "font-size:" + points(style.sizePt) + ";";
        if (style.bold != base.bold) rules += style.bold ? "font-weight:bold;" : "font-weight:normal;";
        if (style.italic != base.italic) rules += style.italic ? "font-style:italic;" : "font-style:normal;";
        if (style.underline || style.strike) rules += std::string("text-decoration:") + (style.underline ? "underline " : "") + (style.strike ? "line-through" : "") + ";";
        if (style.smallCaps) rules += "font-variant:small-caps;";
        if (style.color && style.color != base.color) rules += "color:" + css(*style.color) + ";";
        if (style.background) rules += "background:" + css(*style.background) + ";";
        if (style.code) rules += "font-family:Consolas,monospace;";
        if (style.script != Script::None) {
            rules += std::string("vertical-align:") + (style.script == Script::Superscript ? "super" : "sub") + ";line-height:0;";
            const double size = style.sizePt > 0 ? style.sizePt : base.sizePt;
            if (size > 0) rules += "font-size:" + points(size * 0.65) + ";";
        }
        return rules;
    }

    std::string pictureAddress(std::size_t index) {
        if (const auto known = addresses_.find(index); known != addresses_.end()) return known->second;
        std::string where;
        if (index < document_.pictures.size()) {
            const auto ready = browserPicture(document_.pictures[index]);
            if (ready) {
                if (embed_) where = "data:" + ready->type + ";base64," + base64(ready->bytes);
                else {
                    where = "picture" + std::to_string(index + 1) + "." + extension(ready->type);
                    result_.files.push_back({where, ready->type, ready->bytes});
                }
            }
        }
        return addresses_[index] = where;
    }

    void inlines(std::string& html, const std::vector<Inline>& content) {
        for (const auto& part : content) {
            const bool linked = !part.link.empty() && part.kind != Inline::Kind::Anchor;
            if (linked) html += "<a href=\"" + address(part.link) + "\">";
            switch (part.kind) {
            case Inline::Kind::Text: {
                const auto rules = textRules(part.style, base_);
                if (part.text.empty()) break;
                html += rules.empty() ? escapeHtml(part.text) : "<span" + styleClass(rules, 't') + ">" + escapeHtml(part.text) + "</span>";
                break;
            }
            case Inline::Kind::LineBreak: html += "<br>"; break;
            case Inline::Kind::PageBreak: html += "<div class=\"b\"></div>"; break;
            case Inline::Kind::Math:
                if (part.style.sizePt > 0 && part.style.sizePt != base_.sizePt) {
                    html += "<span" + styleClass("font-size:" + points(part.style.sizePt) + ";", 't') + ">" + part.mathml + "</span>";
                } else html += part.mathml;
                break;
            case Inline::Kind::Anchor: html += "<span id=\"" + anchor(part.text) + "\"></span>"; break;
            case Inline::Kind::Note:
                html += std::format("<sup><a id=\"r{0}\" href=\"#n{0}\">{0}</a></sup>", part.index + 1);
                break;
            case Inline::Kind::Image: {
                const auto where = pictureAddress(part.index);
                if (where.empty()) html += escapeHtml(part.text);
                else {
                    html += "<img src=\"" + where + "\" alt=\"" + escapeHtml(part.text) + "\"";
                    if (part.widthPt > 0) html += " style=\"width:" + points(part.widthPt) + (part.heightPt > 0 ? std::format(";aspect-ratio:{:.5g}", part.widthPt / part.heightPt) : "") + "\"";
                    html += ">";
                }
                break;
            }
            default: break;
            }
            if (linked) html += "</a>";
        }
    }

    static std::string edgeRules(const std::array<Edge, 4>& edges) {
        constexpr std::array<std::string_view, 4> sides{"top", "right", "bottom", "left"};
        std::string rules;
        for (std::size_t side = 0; side < 4; ++side) {
            if (edges[side].widthPt > 0) rules += std::format("border-{}:{} solid {};", sides[side], points(edges[side].widthPt), css(edges[side].color));
        }
        return rules;
    }

    TextStyle dominant(const Block& block) const {
        TextStyle style = document_.text;
        std::size_t longest = 0;
        for (const auto& part : block.content) {
            if (part.kind != Inline::Kind::Text && part.kind != Inline::Kind::Math) continue;
            const auto length = part.text.size() + 1;
            if (length <= longest || part.style.script != Script::None) continue;
            longest = length;
            if (part.style.sizePt > 0) style.sizePt = part.style.sizePt;
            if (!part.style.font.empty() && part.kind == Inline::Kind::Text) style.font = part.style.font;
        }
        return style;
    }

    std::string blockRules(const Block& block) const {
        std::string rules = textRules(base_, document_.text);
        if (block.align != Align::Start) rules += std::string("text-align:") + (block.align == Align::Center ? "center" : block.align == Align::End ? "right" : "justify") + ";";
        const double left = block.leftPt + 24 * block.quote;
        if (left != 0) rules += (left > 0 ? "padding-left:" : "margin-left:") + points(left) + ";";
        if (block.rightPt != 0) rules += "margin-right:" + points(block.rightPt) + ";";
        if (block.firstPt != 0) rules += "text-indent:" + points(block.firstPt) + ";";
        if (block.beforePt > 0) rules += "margin-top:" + points(block.beforePt) + ";";
        if (block.afterPt > 0) rules += "margin-bottom:" + points(block.afterPt) + ";";
        if (block.linePt > 0) rules += "line-height:" + points(block.linePt) + ";";
        else if (block.minimumLinePt > 0) rules += std::format("line-height:max({},{}em);", points(block.minimumLinePt), lineHeight(base_.font));
        else if (const double factor = (block.lineFactor > 0 ? block.lineFactor : 1) * lineHeight(base_.font); std::abs(factor - lineHeight(document_.text.font)) > 0.001) {
            rules += std::format("line-height:{:.4g};", factor);
        }
        if (block.background) rules += "background:" + css(*block.background) + ";";
        rules += edgeRules(block.edges);
        constexpr std::array<std::string_view, 4> sides{"top", "right", "bottom", "left"};
        for (std::size_t side = 0; side < 4; ++side) {
            const auto& edge = block.edges[side];
            if (edge.widthPt <= 0) continue;
            const double own = side == 3 && left > 0 ? left : side == 1 && block.rightPt > 0 ? block.rightPt : 0;
            if (side == 0 || side == 2) rules += std::format("padding-{}:{};", sides[side], points(edge.spacePt));
            else rules += std::format("padding-{0}:{1};margin-{0}:{2};", sides[side], points(edge.spacePt), points(own - edge.spacePt - edge.widthPt));
        }
        if (block.pageBreakBefore) rules += "break-before:page;";
        if (block.keepWithNext) rules += "break-after:avoid;";
        return rules;
    }

    void marker(std::string& html, const Block& block) {
        if (!block.item || block.item->marker.empty()) return;
        TextStyle style = base_;
        for (const auto& part : block.content) {
            if (part.kind != Inline::Kind::Text) continue;
            style = part.style;
            style.underline = style.strike = false;
            style.background.reset();
            style.script = Script::None;
            break;
        }
        auto rules = textRules(style, base_);
        rules += block.firstPt < 0 ? "min-width:" + points(-block.firstPt) + ";" : "margin-right:6pt;";
        html += "<span class=\"m " + styleClass(rules, 't').substr(8) + ">" + escapeHtml(block.item->marker) + "</span>";
    }

    void leader(std::string& html, const Block& block) {
        std::vector<Inline> left, right;
        bool passed = false;
        for (const auto& part : block.content) {
            const auto tab = passed || part.kind != Inline::Kind::Text ? std::string::npos : part.text.rfind('\t');
            if (tab == std::string::npos) (passed ? right : left).push_back(part);
            else {
                left.push_back(part);
                left.back().text.resize(tab);
                right.push_back(part);
                right.back().text.erase(0, tab + 1);
                passed = true;
            }
        }
        html += "<span>";
        marker(html, block);
        inlines(html, left);
        html += "</span><i></i><span>";
        inlines(html, right);
        html += "</span>";
    }

    void paragraph(std::string& html, const Block& block) {
        std::vector<Inline> content;
        auto own = block;
        base_ = dominant(block);
        const auto flush = [&](bool last) {
            own.content = std::move(content);
            content.clear();
            const std::string tag = block.kind == Block::Kind::Heading ? "h" + std::to_string(std::clamp(block.level, 1, 6)) : "p";
            auto rules = styleClass(blockRules(own), 'p');
            if (own.leaderTab) rules = rules.empty() ? " class=\"l\"" : " class=\"l " + rules.substr(8);
            html += "<" + tag + rules + ">";
            std::string inner;
            if (own.leaderTab) leader(inner, own);
            else {
                marker(inner, own);
                inlines(inner, own.content);
            }
            if (inner.empty()) {
                const auto size = own.content.empty() ? 0 : own.content.front().style.sizePt;
                inner = size > 0 ? "<span" + styleClass("font-size:" + points(size), 't') + ">&nbsp;</span>" : "&nbsp;";
            }
            html += inner + "</" + tag + ">\n";
            if (!last) {
                own.item.reset();
                own.beforePt = 0;
                own.firstPt = 0;
                own.pageBreakBefore = false;
            }
        };
        for (std::size_t at = 0; at < block.content.size(); ++at) {
            if (block.content[at].kind != Inline::Kind::PageBreak) {
                content.push_back(block.content[at]);
                continue;
            }
            if (!content.empty()) flush(false);
            html += "<div class=\"b\"></div>\n";
            if (at + 1 == block.content.size()) {
                base_ = document_.text;
                return;
            }
        }
        flush(true);
        base_ = document_.text;
    }

    void table(std::string& html, const Block& block) {
        double total = 0;
        for (const auto width : block.columnsPt) total += width;
        std::string rules;
        if (total > 0) rules += "width:" + points(total) + ";";
        else rules += "table-layout:auto;";
        if (block.beforePt > 0) rules += "margin-top:" + points(block.beforePt) + ";";
        if (block.align == Align::Center) rules += "margin-left:auto;margin-right:auto;";
        else if (block.align == Align::End) rules += "margin-left:auto;";
        else if (block.leftPt != 0) rules += "margin-left:" + points(block.leftPt) + ";";
        html += "<table" + styleClass(rules, 'p') + ">";
        if (total > 0) {
            html += "<colgroup>";
            for (const auto width : block.columnsPt) html += std::format("<col style=\"width:{:.4g}%\">", width / total * 100);
            html += "</colgroup>";
        }
        bool head = !block.rows.empty() && block.rows.front().header;
        html += head ? "<thead>" : "<tbody>";
        for (const auto& row : block.rows) {
            if (head && !row.header) {
                html += "</thead><tbody>";
                head = false;
            }
            html += row.heightPt > 0 ? "<tr style=\"height:" + points(row.heightPt) + "\">" : "<tr>";
            for (const auto& cell : row.cells) {
                const auto& space = cell.paddingPt;
                auto look = std::format("padding:{} {} {} {};", points(space[0]), points(space[1]), points(space[2]), points(space[3]));
                look += edgeRules(cell.edges);
                if (cell.background) look += "background:" + css(*cell.background) + ";";
                if (cell.vertical != Align::Start) look += cell.vertical == Align::Center ? "vertical-align:middle;" : "vertical-align:bottom;";
                html += "<td" + styleClass(look, 'c');
                if (cell.columns > 1) html += std::format(" colspan=\"{}\"", cell.columns);
                if (cell.rows > 1) html += std::format(" rowspan=\"{}\"", cell.rows);
                html += ">";
                blocks(html, cell.blocks);
                html += "</td>";
            }
            html += "</tr>\n";
        }
        html += head ? "</thead></table>\n" : "</tbody></table>\n";
    }

    void blocks(std::string& html, const std::vector<Block>& list) {
        double pending = 0;
        bool newPage = false;
        for (const auto& source : list) {
            auto block = source;
            block.beforePt = newPage ? 0 : pending + block.beforePt;
            pending = block.afterPt;
            if (&source != &list.back()) block.afterPt = 0;
            if (block.kind == Block::Kind::Table) table(html, block);
            else if (block.kind == Block::Kind::Rule) html += "<hr>\n";
            else if (block.kind == Block::Kind::Code) html += "<pre>" + escapeHtml(plainText(block.content)) + "</pre>\n";
            else paragraph(html, block);
            newPage = !block.content.empty() && block.content.back().kind == Inline::Kind::PageBreak;
        }
    }

    void notes(std::string& html) {
        if (document_.notes.empty()) return;
        html += "<div class=\"n\">";
        for (std::size_t at = 0; at < document_.notes.size(); ++at) {
            html += std::format("<div id=\"n{0}\"><a href=\"#r{0}\">{0}</a> ", at + 1);
            blocks(html, document_.notes[at]);
            html += "</div>";
        }
        html += "</div>\n";
    }

    const Document& document_;
    bool embed_;
    TextStyle base_;
    PageMarkup result_;
    std::map<std::string, std::string> classes_;
    std::map<std::size_t, std::string> addresses_;
};

class Semantic {
public:
    Semantic(const Document& document, const std::function<std::string(std::size_t)>& pictureAddress) : document_(document), pictureAddress_(pictureAddress) {}

    std::string write() {
        std::string html;
        blocks(html, document_.blocks);
        for (std::size_t at = 0; at < document_.notes.size(); ++at) {
            if (at == 0) html += "<hr>";
            html += std::format("<div id=\"n{}\">", at + 1);
            blocks(html, document_.notes[at]);
            html += "</div>";
        }
        return html;
    }

private:
    void inlines(std::string& html, const std::vector<Inline>& content, bool heading) {
        for (const auto& part : content) {
            const bool linked = !part.link.empty() && part.kind != Inline::Kind::Anchor;
            if (linked) html += "<a href=\"" + address(part.link) + "\">";
            if (part.kind == Inline::Kind::Text) {
                std::vector<std::string_view> tags;
                if (part.style.bold && !heading) tags.push_back("strong");
                if (part.style.italic) tags.push_back("em");
                if (part.style.underline && !linked) tags.push_back("u");
                if (part.style.strike) tags.push_back("s");
                if (part.style.code) tags.push_back("code");
                if (part.style.script != Script::None) tags.push_back(part.style.script == Script::Superscript ? "sup" : "sub");
                if (part.text.find_first_not_of(" \t") == std::string::npos) tags.clear();
                for (const auto tag : tags) html += "<" + std::string(tag) + ">";
                html += escapeHtml(part.text);
                for (auto tag = tags.rbegin(); tag != tags.rend(); ++tag) html += "</" + std::string(*tag) + ">";
            } else if (part.kind == Inline::Kind::LineBreak) html += "<br>";
            else if (part.kind == Inline::Kind::Math) html += escapeHtml(part.text);
            else if (part.kind == Inline::Kind::Note) html += std::format("<sup><a href=\"#n{0}\">{0}</a></sup>", part.index + 1);
            else if (part.kind == Inline::Kind::Image) {
                const auto where = pictureAddress_ ? pictureAddress_(part.index) : std::string{};
                html += where.empty() ? escapeHtml(part.text) : "<img src=\"" + escapeHtml(where) + "\" alt=\"" + escapeHtml(part.text) + "\">";
            }
            if (linked) html += "</a>";
        }
    }

    void table(std::string& html, const Block& block) {
        html += "<table>";
        bool first = true;
        for (const auto& row : block.rows) {
            html += "<tr>";
            for (const auto& cell : row.cells) {
                const std::string tag = first ? "th" : "td";
                html += "<" + tag;
                if (cell.columns > 1) html += std::format(" colspan=\"{}\"", cell.columns);
                if (cell.rows > 1) html += std::format(" rowspan=\"{}\"", cell.rows);
                html += ">";
                if (cell.blocks.size() == 1 && cell.blocks.front().kind == Block::Kind::Paragraph && !cell.blocks.front().item) inlines(html, cell.blocks.front().content, first);
                else blocks(html, cell.blocks);
                html += "</" + tag + ">";
            }
            html += "</tr>";
            first = false;
        }
        html += "</table>\n";
    }

    void blocks(std::string& html, const std::vector<Block>& list) {
        std::vector<std::string> open;
        int quote = 0;
        const auto closeTo = [&](std::size_t depth) {
            while (open.size() > depth) {
                html += "</li></" + open.back() + ">";
                open.pop_back();
            }
        };
        for (const auto& block : list) {
            const bool listed = block.item && block.kind == Block::Kind::Paragraph;
            if (!listed || block.quote != quote) closeTo(0);
            for (; quote < block.quote; ++quote) html += "<blockquote>";
            for (; quote > block.quote; --quote) html += "</blockquote>";
            if (block.kind == Block::Kind::Table) table(html, block);
            else if (block.kind == Block::Kind::Rule) html += "<hr>\n";
            else if (block.kind == Block::Kind::Code) html += "<pre><code>" + escapeHtml(plainText(block.content)) + "</code></pre>\n";
            else if (listed) {
                const auto depth = static_cast<std::size_t>(std::clamp(block.item->level, 0, 8)) + 1;
                const std::string tag = block.item->ordered ? "ol" : "ul";
                closeTo(depth);
                if (open.size() == depth && open.back() != tag) closeTo(depth - 1);
                if (open.size() == depth) html += "</li><li>";
                while (open.size() < depth) {
                    const bool own = open.size() + 1 == depth;
                    html += "<" + (own ? tag : std::string("ul")) + (own && block.item->ordered && block.item->number != 1 ? std::format(" start=\"{}\"", block.item->number) : "") + "><li>";
                    open.push_back(own ? tag : "ul");
                }
                inlines(html, block.content, false);
            } else {
                std::string inner;
                if (block.item && !block.item->marker.empty()) inner += escapeHtml(block.item->marker) + " ";
                inlines(inner, block.content, block.kind == Block::Kind::Heading);
                if (inner.find_first_not_of(" \t") == std::string::npos) continue;
                const std::string tag = block.kind == Block::Kind::Heading ? "h" + std::to_string(std::clamp(block.level, 1, 6)) : "p";
                html += "<" + tag + ">" + inner + "</" + tag + ">\n";
            }
        }
        closeTo(0);
        for (; quote > 0; --quote) html += "</blockquote>";
    }

    const Document& document_;
    const std::function<std::string(std::size_t)>& pictureAddress_;
};

}

PageMarkup styledHtml(const Document& document, bool embedPictures) {
    return Styled(document, embedPictures).write();
}

std::string semanticHtml(const Document& document, const std::function<std::string(std::size_t)>& pictureAddress) {
    return Semantic(document, pictureAddress).write();
}

}
