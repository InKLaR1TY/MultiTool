#include "slides.h"

#include "formats/html.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <map>
#include <numbers>

namespace mt::documents {
namespace {

using formats::escapeHtml;

std::string decimal(double amount) {
    auto text = std::format("{:.2f}", std::abs(amount) < 0.005 ? 0.0 : amount);
    while (text.ends_with('0')) text.pop_back();
    if (text.ends_with('.')) text.pop_back();
    return text;
}

std::string points(double amount) {
    return decimal(amount) + "pt";
}

std::string rgb(std::uint32_t color, double alpha = 1) {
    if (alpha >= 0.999) return std::format("#{:06x}", color & 0xFFFFFF);
    return std::format("rgba({},{},{},{})", color >> 16 & 255, color >> 8 & 255, color & 255, decimal(std::clamp(alpha, 0.0, 1.0)));
}

std::string fontName(std::string_view font) {
    std::string clean;
    for (const char letter : font) {
        if (letter != '\'' && letter != '"' && letter != ';' && letter != '<' && letter != '>' && letter != '\\' && letter != '{' && letter != '}') clean += letter;
    }
    return clean.empty() ? "sans-serif" : "'" + clean + "',sans-serif";
}

std::string base64(formats::ByteView bytes) {
    static constexpr char alphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string text;
    text.reserve((bytes.size() + 2) / 3 * 4);
    for (std::size_t at = 0; at < bytes.size(); at += 3) {
        const std::uint32_t chunk = static_cast<std::uint32_t>(bytes[at]) << 16 | (at + 1 < bytes.size() ? static_cast<std::uint32_t>(bytes[at + 1]) << 8 : 0u) |
            (at + 2 < bytes.size() ? static_cast<std::uint32_t>(bytes[at + 2]) : 0u);
        text += alphabet[chunk >> 18 & 63];
        text += alphabet[chunk >> 12 & 63];
        text += at + 1 < bytes.size() ? alphabet[chunk >> 6 & 63] : '=';
        text += at + 2 < bytes.size() ? alphabet[chunk & 63] : '=';
    }
    return text;
}

std::string extension(std::string_view type) {
    if (type == "image/jpeg") return "jpg";
    if (type == "image/svg+xml") return "svg";
    const auto slash = type.find('/');
    return slash == std::string_view::npos ? "bin" : std::string(type.substr(slash + 1));
}

std::string polygon(std::string_view geometry, double width, double height) {
    const double small = std::min(width, height);
    std::vector<std::pair<double, double>> corners;
    const auto add = [&](double x, double y) { corners.emplace_back(x, y); };
    if (geometry == "triangle") {
        add(width / 2, 0), add(width, height), add(0, height);
    } else if (geometry == "rtTriangle") {
        add(0, 0), add(width, height), add(0, height);
    } else if (geometry == "diamond") {
        add(width / 2, 0), add(width, height / 2), add(width / 2, height), add(0, height / 2);
    } else if (geometry == "parallelogram") {
        const double cut = small * 0.25;
        add(cut, 0), add(width, 0), add(width - cut, height), add(0, height);
    } else if (geometry == "trapezoid") {
        const double cut = small * 0.25;
        add(cut, 0), add(width - cut, 0), add(width, height), add(0, height);
    } else if (geometry == "pentagon") {
        add(width / 2, 0), add(width, height * 0.38), add(width * 0.81, height), add(width * 0.19, height), add(0, height * 0.38);
    } else if (geometry == "hexagon") {
        const double cut = small * 0.25;
        add(cut, 0), add(width - cut, 0), add(width, height / 2), add(width - cut, height), add(cut, height), add(0, height / 2);
    } else if (geometry == "octagon") {
        const double cut = small * 0.29;
        add(cut, 0), add(width - cut, 0), add(width, cut), add(width, height - cut), add(width - cut, height), add(cut, height), add(0, height - cut), add(0, cut);
    } else if (geometry == "homePlate" || geometry == "chevron") {
        const double cut = std::min(small * 0.5, width);
        add(0, 0), add(width - cut, 0), add(width, height / 2), add(width - cut, height), add(0, height);
        if (geometry == "chevron") add(cut, height / 2);
    } else if (geometry == "rightArrow" || geometry == "leftArrow") {
        const double head = std::min(height * 0.5, width);
        const bool left = geometry == "leftArrow";
        const auto x = [&](double value) { return left ? width - value : value; };
        add(x(0), height * 0.25), add(x(width - head), height * 0.25), add(x(width - head), 0), add(x(width), height / 2),
            add(x(width - head), height), add(x(width - head), height * 0.75), add(x(0), height * 0.75);
    } else if (geometry == "upArrow" || geometry == "downArrow") {
        const double head = std::min(width * 0.5, height);
        const bool up = geometry == "upArrow";
        const auto y = [&](double value) { return up ? height - value : value; };
        add(width * 0.25, y(0)), add(width * 0.25, y(height - head)), add(0, y(height - head)), add(width / 2, y(height)),
            add(width, y(height - head)), add(width * 0.75, y(height - head)), add(width * 0.75, y(0));
    } else if (geometry == "star5") {
        for (int at = 0; at < 10; ++at) {
            const double angle = -std::numbers::pi / 2 + at * std::numbers::pi / 5;
            const double radius = at % 2 == 0 ? 0.5 : 0.19;
            add(width / 2 + std::cos(angle) * radius * width, height / 2 + std::sin(angle) * radius * height);
        }
    }
    std::string text;
    for (const auto& [x, y] : corners) text += (text.empty() ? "" : " ") + decimal(x) + "," + decimal(y);
    return text;
}

bool lineGeometry(std::string_view geometry) {
    return geometry == "line" || geometry.find("Connector") != std::string_view::npos;
}

class Writer {
public:
    Writer(const Presentation& presentation, bool embed) : presentation_(presentation), embed_(embed) {}

    PageMarkup write(bool hiddenSlides) {
        auto& html = markup_.html;
        html = "<!DOCTYPE html>\n<html";
        if (!presentation_.language.empty()) html += " lang=\"" + escapeHtml(presentation_.language) + "\"";
        const auto width = points(presentation_.widthPt), height = points(presentation_.heightPt);
        html += "><head><meta charset=\"utf-8\"><title>" + escapeHtml(presentation_.title) + "</title><style>\n";
        html += std::format("@page{{size:{} {};margin:0}}\n", width, height);
        html += "*{box-sizing:border-box}\nhtml,body{margin:0;padding:0}\nbody{-webkit-print-color-adjust:exact;print-color-adjust:exact}\n";
        html += std::format(".slide{{position:relative;overflow:hidden;width:{};height:{};break-after:page;page-break-after:always}}\n", width, height);
        html += ".slide:last-child{break-after:auto;page-break-after:auto}\n"
            "@media screen{body{background:#808080}.slide{margin:12pt auto;box-shadow:0 1pt 4pt rgba(0,0,0,.4)}}\n"
            ".e{position:absolute}\n.g{position:absolute;left:0;top:0;width:100%;height:100%;overflow:visible}\n"
            ".t{position:absolute;left:0;top:0;width:100%;height:100%;display:flex;flex-direction:column;white-space:pre-wrap;overflow-wrap:break-word}\n"
            ".t.n{white-space:pre}\n.slide p{margin:0}\n.c{position:absolute;overflow:hidden}\n.c img{position:absolute;display:block;max-width:none}\n"
            "table.k{position:absolute;border-collapse:collapse;table-layout:fixed}\ntable.k td{white-space:pre-wrap;overflow-wrap:break-word}\n"
            ".b{display:inline-block;text-indent:0}\na{color:inherit}\n</style></head><body>\n";
        for (const auto& slide : presentation_.slides) {
            if (slide.hidden && !hiddenSlides) continue;
            html += "<section class=\"slide\" style=\"" + background(slide.background) + "\">";
            for (const auto& shape : slide.shapes) writeShape(shape);
            html += "</section>\n";
        }
        html += "</body></html>\n";
        return std::move(markup_);
    }

private:
    std::string address(std::size_t index) {
        if (const auto known = addresses_.find(index); known != addresses_.end()) return known->second;
        std::string where;
        if (index < presentation_.pictures.size()) {
            const auto ready = browserPicture(presentation_.pictures[index]);
            if (ready) {
                if (embed_) where = "data:" + ready->type + ";base64," + base64(ready->bytes);
                else {
                    where = "picture" + std::to_string(index + 1) + "." + extension(ready->type);
                    markup_.files.push_back({where, ready->type, ready->bytes});
                }
            }
        }
        addresses_.emplace(index, where);
        return where;
    }

    std::string background(const SlideFill& fill) {
        if (fill.kind == SlideFill::Kind::Solid) return "background:" + rgb(fill.color, fill.alpha);
        if (fill.kind == SlideFill::Kind::Picture) {
            const auto where = address(fill.picture);
            if (!where.empty()) return "background:url('" + escapeHtml(where) + "') center/100% 100% no-repeat";
        }
        return {};
    }

    static std::string frame(const SlideShape& shape) {
        std::string style = "left:" + points(shape.xPt) + ";top:" + points(shape.yPt) + ";width:" + points(shape.widthPt) + ";height:" + points(shape.heightPt);
        std::string transform;
        if (std::abs(shape.rotation) > 0.01) transform += "rotate(" + decimal(shape.rotation) + "deg)";
        if (shape.flipH || shape.flipV) transform += std::string(transform.empty() ? "" : " ") + "scale(" + (shape.flipH ? "-1" : "1") + "," + (shape.flipV ? "-1" : "1") + ")";
        if (!transform.empty()) style += ";transform:" + transform;
        return style;
    }

    static std::string runStyle(const TextStyle& style, double scale) {
        std::string css = "font-family:" + fontName(style.font) + ";font-size:" + points((style.sizePt > 0 ? style.sizePt : 18) * scale * (style.script == Script::None ? 1 : 0.66));
        if (style.bold) css += ";font-weight:bold";
        if (style.italic) css += ";font-style:italic";
        if (style.underline || style.strike) css += std::string(";text-decoration:") + (style.underline ? "underline" : "") + (style.underline && style.strike ? " " : "") + (style.strike ? "line-through" : "");
        if (style.smallCaps) css += ";font-variant:small-caps";
        if (style.script == Script::Superscript) css += ";vertical-align:super";
        if (style.script == Script::Subscript) css += ";vertical-align:sub";
        if (style.color) css += ";color:" + rgb(*style.color);
        if (style.background) css += ";background:" + rgb(*style.background);
        return css;
    }

    void writeParagraph(const SlideParagraph& paragraph, double scale, double reduction) {
        auto& html = markup_.html;
        const auto sizeOf = [](const TextStyle& text) { return text.sizePt > 0 ? text.sizePt : 18; };
        double size = sizeOf(paragraph.base) * scale;
        for (bool first = true; const auto& run : paragraph.runs) {
            if (run.lineBreak || run.text.empty()) continue;
            size = first ? sizeOf(run.style) * scale : std::min(size, sizeOf(run.style) * scale);
            first = false;
        }
        std::string style = "font-family:" + fontName(paragraph.base.font) + ";font-size:" + points(size);
        if (paragraph.base.color) style += ";color:" + rgb(*paragraph.base.color);
        if (paragraph.align == Align::Center) style += ";text-align:center";
        else if (paragraph.align == Align::End) style += ";text-align:right";
        else if (paragraph.align == Align::Justify) style += ";text-align:justify";
        if (paragraph.marginPt > 0) style += ";margin-left:" + points(paragraph.marginPt);
        if (std::abs(paragraph.indentPt) > 0.01) style += ";text-indent:" + points(paragraph.indentPt);
        if (paragraph.beforePt > 0) style += ";margin-top:" + points(paragraph.beforePt * (1 - reduction));
        if (paragraph.afterPt > 0) style += ";margin-bottom:" + points(paragraph.afterPt * (1 - reduction));
        const double factor = std::max(0.3, (paragraph.lineFactor > 0 ? paragraph.lineFactor : 1) - reduction);
        style += ";line-height:" + decimal(factor * 1.2);
        html += "<p style=\"" + escapeHtml(style) + "\">";
        if (!paragraph.bullet.empty()) {
            const TextStyle& first = paragraph.runs.empty() ? paragraph.base : paragraph.runs.front().style;
            TextStyle sign = first;
            sign.underline = sign.strike = false;
            sign.script = Script::None;
            if (paragraph.bulletColor) sign.color = *paragraph.bulletColor;
            std::string css = runStyle(sign, scale);
            if (paragraph.indentPt < 0) css += ";min-width:" + points(-paragraph.indentPt);
            else css += ";padding-right:" + points(size * 0.3);
            html += "<span class=\"b\" style=\"" + escapeHtml(css) + "\">" + escapeHtml(paragraph.bullet) + "</span>";
        }
        bool written = false;
        for (const auto& run : paragraph.runs) {
            if (run.lineBreak) {
                html += "<br>";
                continue;
            }
            if (run.text.empty()) continue;
            written = true;
            const auto span = "<span style=\"" + escapeHtml(runStyle(run.style, scale)) + "\">" + escapeHtml(run.text) + "</span>";
            html += run.link.empty() ? span : "<a href=\"" + escapeHtml(run.link) + "\">" + span + "</a>";
        }
        if (!written) html += "<br>";
        html += "</p>";
    }

    void writeText(const SlideShape& shape) {
        if (shape.paragraphs.empty()) return;
        auto& html = markup_.html;
        std::string style = "padding:" + points(shape.insetPt[0]) + " " + points(shape.insetPt[1]) + " " + points(shape.insetPt[2]) + " " + points(shape.insetPt[3]);
        if (shape.vertical == Align::Center) style += ";justify-content:center";
        else if (shape.vertical == Align::End) style += ";justify-content:flex-end";
        if (shape.flipH || shape.flipV) style += std::string(";transform:scale(") + (shape.flipH ? "-1" : "1") + "," + (shape.flipV ? "-1" : "1") + ")";
        html += std::string("<div class=\"t") + (shape.wrap ? "" : " n") + "\" style=\"" + style + "\">";
        for (const auto& paragraph : shape.paragraphs) writeParagraph(paragraph, shape.fontScale, shape.lineReduction);
        html += "</div>";
    }

    void writePicture(const SlideShape& shape) {
        const auto where = address(shape.picture);
        if (where.empty()) return;
        auto& html = markup_.html;
        const double left = shape.crop[0], top = shape.crop[1], right = shape.crop[2], bottom = shape.crop[3];
        const double spanX = std::max(0.01, 1 - left - right), spanY = std::max(0.01, 1 - top - bottom);
        const double width = shape.widthPt / spanX, height = shape.heightPt / spanY;
        std::string style = frame(shape);
        if (shape.geometry == "ellipse") style += ";border-radius:50%";
        else if (shape.geometry == "roundRect") style += ";border-radius:" + points(std::min(shape.widthPt, shape.heightPt) * shape.corner);
        if (shape.line.widthPt > 0) style += ";outline:" + points(shape.line.widthPt) + (shape.line.dashed ? " dashed " : " solid ") + rgb(shape.line.color, shape.line.alpha);
        html += "<div class=\"c\" style=\"" + style + "\"><img src=\"" + escapeHtml(where) + "\" alt=\"" + escapeHtml(shape.description) + "\" style=\"left:" +
            points(-left * width) + ";top:" + points(-top * height) + ";width:" + points(width) + ";height:" + points(height) + "\"></div>";
    }

    void writeTable(const SlideShape& shape) {
        auto& html = markup_.html;
        double total = 0;
        for (const double width : shape.columnsPt) total += width;
        html += "<table class=\"k\" style=\"left:" + points(shape.xPt) + ";top:" + points(shape.yPt) + ";width:" + points(total > 0 ? total : shape.widthPt) + "\"><colgroup>";
        for (const double width : shape.columnsPt) html += "<col style=\"width:" + points(width) + "\">";
        html += "</colgroup>";
        for (const auto& row : shape.rows) {
            html += "<tr" + (row.heightPt > 0 ? " style=\"height:" + points(row.heightPt) + "\"" : std::string{}) + ">";
            for (const auto& cell : row.cells) {
                html += "<td";
                if (cell.columns > 1) html += " colspan=\"" + std::to_string(cell.columns) + "\"";
                if (cell.rows > 1) html += " rowspan=\"" + std::to_string(cell.rows) + "\"";
                std::string style = "padding:" + points(cell.insetPt[0]) + " " + points(cell.insetPt[1]) + " " + points(cell.insetPt[2]) + " " + points(cell.insetPt[3]);
                style += cell.vertical == Align::Center ? ";vertical-align:middle" : cell.vertical == Align::End ? ";vertical-align:bottom" : ";vertical-align:top";
                if (cell.fill.kind == SlideFill::Kind::Solid) style += ";background:" + rgb(cell.fill.color, cell.fill.alpha);
                static constexpr std::array<std::string_view, 4> sides{"top", "right", "bottom", "left"};
                for (std::size_t at = 0; at < sides.size(); ++at) {
                    const auto& edge = cell.edges[at];
                    if (edge.widthPt > 0) style += ";border-" + std::string(sides[at]) + ":" + points(edge.widthPt) + (edge.dashed ? " dashed " : " solid ") + rgb(edge.color, edge.alpha);
                }
                html += " style=\"" + style + "\">";
                for (const auto& paragraph : cell.paragraphs) writeParagraph(paragraph, 1, 0);
                html += "</td>";
            }
            html += "</tr>";
        }
        html += "</table>";
    }

    static std::string arrows(const SlideShape& shape) {
        const double length = std::hypot(shape.widthPt, shape.heightPt);
        if (length < 0.1 || shape.line.widthPt <= 0) return {};
        const double x = shape.widthPt / length, y = shape.heightPt / length;
        const double size = std::min(std::max(shape.line.widthPt * 3, 4.0), length), half = size / 2;
        const auto head = [&](double tipX, double tipY, double way) {
            const double backX = tipX - x * size * way, backY = tipY - y * size * way;
            return "<polygon points=\"" + decimal(tipX) + "," + decimal(tipY) + " " + decimal(backX - y * half) + "," + decimal(backY + x * half) + " " +
                decimal(backX + y * half) + "," + decimal(backY - x * half) + "\" fill=\"" + rgb(shape.line.color) + "\"/>";
        };
        return (shape.line.startArrow ? head(0, 0, -1) : std::string{}) + (shape.line.endArrow ? head(shape.widthPt, shape.heightPt, 1) : std::string{});
    }

    void writeShape(const SlideShape& shape) {
        if (shape.kind == SlideShape::Kind::Group) {
            for (const auto& child : shape.children) writeShape(child);
            return;
        }
        if (shape.kind == SlideShape::Kind::Table) {
            writeTable(shape);
            return;
        }
        if (shape.kind == SlideShape::Kind::Picture) {
            writePicture(shape);
            if (!shape.paragraphs.empty()) {
                markup_.html += "<div class=\"e\" style=\"" + frame(shape) + "\">";
                writeText(shape);
                markup_.html += "</div>";
            }
            return;
        }
        auto& html = markup_.html;
        std::string style = frame(shape);
        const bool line = lineGeometry(shape.geometry);
        const auto corners = line ? std::string{} : polygon(shape.geometry, shape.widthPt, shape.heightPt);
        const bool drawn = line || !corners.empty();
        if (!drawn) {
            if (shape.fill.kind != SlideFill::Kind::None) style += ";" + background(shape.fill);
            if (shape.line.widthPt > 0) style += ";border:" + points(shape.line.widthPt) + (shape.line.dashed ? " dashed " : " solid ") + rgb(shape.line.color, shape.line.alpha);
            if (shape.geometry == "ellipse" || shape.geometry == "flowChartConnector") style += ";border-radius:50%";
            else if (shape.geometry == "roundRect") style += ";border-radius:" + points(std::min(shape.widthPt, shape.heightPt) * shape.corner);
        }
        html += "<div class=\"e\" style=\"" + style + "\">";
        if (drawn) {
            std::string stroke = shape.line.widthPt > 0 ? " stroke=\"" + rgb(shape.line.color) + "\" stroke-width=\"" + decimal(shape.line.widthPt) + "\"" : std::string(" stroke=\"none\"");
            if (shape.line.widthPt > 0 && shape.line.alpha < 0.999) stroke += " stroke-opacity=\"" + decimal(shape.line.alpha) + "\"";
            if (shape.line.dashed) stroke += " stroke-dasharray=\"" + decimal(shape.line.widthPt * 4) + " " + decimal(shape.line.widthPt * 3) + "\"";
            const double width = std::max(shape.widthPt, 1.0), height = std::max(shape.heightPt, 1.0);
            html += "<svg class=\"g\" style=\"width:" + points(width) + ";height:" + points(height) + "\" viewBox=\"0 0 " + decimal(width) + " " + decimal(height) + "\">";
            if (line) html += "<line x1=\"0\" y1=\"0\" x2=\"" + decimal(shape.widthPt) + "\" y2=\"" + decimal(shape.heightPt) + "\"" + stroke + "/>" + arrows(shape);
            else {
                std::string fill = " fill=\"none\"";
                if (shape.fill.kind == SlideFill::Kind::Solid) {
                    fill = " fill=\"" + rgb(shape.fill.color) + "\"";
                    if (shape.fill.alpha < 0.999) fill += " fill-opacity=\"" + decimal(shape.fill.alpha) + "\"";
                }
                html += "<polygon points=\"" + corners + "\"" + fill + stroke + "/>";
            }
            html += "</svg>";
        }
        writeText(shape);
        html += "</div>";
    }

    const Presentation& presentation_;
    bool embed_;
    PageMarkup markup_;
    std::map<std::size_t, std::string> addresses_;
};

std::vector<Inline> inlinesOf(const SlideParagraph& paragraph) {
    std::vector<Inline> content;
    for (const auto& run : paragraph.runs) {
        Inline part;
        if (run.lineBreak) part.kind = Inline::Kind::LineBreak;
        else if (run.text.empty()) continue;
        part.text = run.text;
        part.style = run.style;
        part.link = run.link;
        content.push_back(std::move(part));
    }
    return content;
}

class Flattener {
public:
    Flattener(const Presentation& presentation, Document& document) : presentation_(presentation), document_(document) {}

    void paragraphs(const std::vector<SlideParagraph>& list, std::vector<Block>& out, int quote, std::uint32_t listId) {
        for (const auto& paragraph : list) {
            Block block;
            block.quote = quote;
            block.content = inlinesOf(paragraph);
            if (block.content.empty()) continue;
            block.align = paragraph.align;
            if (!paragraph.bullet.empty()) {
                ListItem item;
                item.level = paragraph.level;
                item.ordered = paragraph.numbered;
                item.marker = paragraph.bullet;
                item.list = listId;
                block.item = item;
            }
            out.push_back(std::move(block));
        }
    }

    void shape(const SlideShape& item, std::vector<Block>& out, std::uint32_t listId) {
        if (item.kind == SlideShape::Kind::Group) {
            for (const auto* child : ordered(item.children)) shape(*child, out, listId);
            return;
        }
        if (item.kind == SlideShape::Kind::Picture && item.picture < presentation_.pictures.size()) {
            const auto found = pictures_.find(item.picture);
            const auto index = found != pictures_.end() ? found->second : pictures_.emplace(item.picture, document_.addPicture(presentation_.pictures[item.picture])).first->second;
            Block block;
            Inline image;
            image.kind = Inline::Kind::Image;
            image.index = index;
            image.text = item.description;
            const double scale = item.widthPt > 450 ? 450 / item.widthPt : 1;
            image.widthPt = item.widthPt * scale;
            image.heightPt = item.heightPt * scale;
            block.content.push_back(std::move(image));
            out.push_back(std::move(block));
        }
        if (item.kind == SlideShape::Kind::Table) {
            Block table;
            table.kind = Block::Kind::Table;
            table.columnsPt = item.columnsPt;
            for (const auto& row : item.rows) {
                Row made;
                made.heightPt = row.heightPt;
                for (const auto& cell : row.cells) {
                    Cell copy;
                    copy.columns = cell.columns;
                    copy.rows = cell.rows;
                    copy.vertical = cell.vertical;
                    if (cell.fill.kind == SlideFill::Kind::Solid) copy.background = cell.fill.color;
                    for (std::size_t at = 0; at < copy.edges.size(); ++at) copy.edges[at] = {cell.edges[at].widthPt, cell.edges[at].color, 0};
                    paragraphs(cell.paragraphs, copy.blocks, 0, listId);
                    if (copy.blocks.empty()) copy.blocks.emplace_back();
                    made.cells.push_back(std::move(copy));
                }
                table.rows.push_back(std::move(made));
            }
            out.push_back(std::move(table));
            return;
        }
        paragraphs(item.paragraphs, out, 0, listId);
    }

    static std::vector<const SlideShape*> ordered(const std::vector<SlideShape>& shapes) {
        std::vector<const SlideShape*> result;
        for (const auto& item : shapes) result.push_back(&item);
        std::ranges::stable_sort(result, [](const SlideShape* left, const SlideShape* right) {
            const auto rowOf = [](const SlideShape* piece) { return std::lround(piece->yPt / 12); };
            if (rowOf(left) != rowOf(right)) return rowOf(left) < rowOf(right);
            return left->xPt < right->xPt;
        });
        return result;
    }

private:
    const Presentation& presentation_;
    Document& document_;
    std::map<std::size_t, std::size_t> pictures_;
};

}

PageMarkup slidesHtml(const Presentation& presentation, bool embedPictures, bool hiddenSlides) {
    return Writer(presentation, embedPictures).write(hiddenSlides);
}

Document slidesDocument(const Presentation& presentation, bool hiddenSlides) {
    Document document;
    document.title = presentation.title;
    document.author = presentation.author;
    document.language = presentation.language;
    document.notices = presentation.notices;
    document.notice("notice.documents.slides_text");
    Flattener flattener(presentation, document);
    std::uint32_t count = 0;
    for (const auto& slide : presentation.slides) {
        if (slide.hidden && !hiddenSlides) continue;
        ++count;
        Block heading;
        heading.kind = Block::Kind::Heading;
        heading.level = 1;
        heading.pageBreakBefore = count > 1;
        Inline text;
        text.text = slide.title.empty() ? std::to_string(count) : slide.title;
        heading.content.push_back(std::move(text));
        document.blocks.push_back(std::move(heading));
        bool titleSkipped = false;
        for (const auto* shape : Flattener::ordered(slide.shapes)) {
            const bool title = shape->placeholder == "title" || shape->placeholder == "ctrTitle";
            if (title && !titleSkipped && !slide.title.empty()) {
                titleSkipped = true;
                continue;
            }
            flattener.shape(*shape, document.blocks, count);
        }
        flattener.paragraphs(slide.notes, document.blocks, 1, count);
    }
    return document;
}

}
