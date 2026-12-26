#include "math.h"
#include "read.h"

#include "formats/xml.h"
#include "formats/zip.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <format>
#include <map>
#include <set>

namespace mt::documents {
namespace {

using formats::XmlNode;
using formats::ZipReader;

struct Failure { Error error; };

std::string_view value(const XmlNode* node, std::string_view name = "val") {
    return node ? node->attribute(name).value_or(std::string_view{}) : std::string_view{};
}

std::optional<double> number(std::string_view text) {
    double result = 0;
    const auto end = text.data() + text.size();
    if (text.empty() || std::from_chars(text.data(), end, result).ec != std::errc{} || !std::isfinite(result)) return {};
    return std::clamp(result, -1e9, 1e9);
}

std::optional<double> twips(const XmlNode* node, std::string_view name) {
    const auto text = value(node, name);
    if (text.ends_with("pt")) return number(text);
    if (text.ends_with("cm") || text.ends_with("mm") || text.ends_with("in")) {
        const auto amount = number(text);
        if (!amount) return {};
        return *amount * (text.ends_with("in") ? 72 : text.ends_with("cm") ? 72 / 2.54 : 72 / 25.4);
    }
    const auto amount = number(text);
    return amount ? std::optional(*amount / 20) : std::nullopt;
}

int integer(std::string_view text, int fallback) {
    const auto parsed = number(text);
    return parsed ? static_cast<int>(std::clamp(*parsed, -1e6, 1e6)) : fallback;
}

std::optional<std::uint32_t> color(std::string_view text) {
    std::uint32_t result = 0;
    if (text.size() != 6 || std::from_chars(text.data(), text.data() + 6, result, 16).ptr != text.data() + 6) return {};
    return result;
}

std::optional<std::uint32_t> highlight(std::string_view name) {
    static const std::map<std::string_view, std::uint32_t> colors{{"yellow", 0xFFFF00}, {"green", 0x00FF00}, {"cyan", 0x00FFFF},
        {"magenta", 0xFF00FF}, {"blue", 0x0000FF}, {"red", 0xFF0000}, {"darkBlue", 0x000080}, {"darkCyan", 0x008080}, {"darkGreen", 0x008000},
        {"darkMagenta", 0x800080}, {"darkRed", 0x800000}, {"darkYellow", 0x808000}, {"darkGray", 0x808080}, {"lightGray", 0xC0C0C0},
        {"black", 0x000000}, {"white", 0xFFFFFF}};
    const auto found = colors.find(name);
    return found == colors.end() ? std::nullopt : std::optional(found->second);
}

bool on(const XmlNode& node) {
    const auto text = value(&node);
    return text != "0" && text != "false" && text != "off" && text != "none";
}

std::string utf8(char32_t code) {
    std::string text;
    if (code < 0x80) text += static_cast<char>(code);
    else if (code < 0x800) text += {static_cast<char>(0xC0 | code >> 6), static_cast<char>(0x80 | (code & 63))};
    else text += {static_cast<char>(0xE0 | code >> 12), static_cast<char>(0x80 | (code >> 6 & 63)), static_cast<char>(0x80 | (code & 63))};
    return text;
}

char32_t symbolCharacter(char32_t code, std::string_view font) {
    const char32_t low = code >= 0xF000 && code <= 0xF0FF ? code - 0xF000 : code;
    if (low < 0x20 || low > 0xFF) return code;
    if (font.starts_with("Wingdings")) {
        switch (low) {
        case 0x6C: return 0x25CF;
        case 0x6E: case 0xA7: return 0x25AA;
        case 0x71: case 0xA8: return 0x2610;
        case 0xFC: return 0x2713;
        case 0xFB: return 0x2717;
        case 0xFE: return 0x2611;
        case 0xD8: return 0x27A2;
        case 0xE0: return 0x2192;
        case 0x76: return 0x2756;
        default: return 0x2022;
        }
    }
    if (font == "Symbol") {
        static constexpr char16_t letters[] = u"ΑΒΧΔΕΦΓΗΙϑΚΛΜΝΟΠΘΡΣΤΥςΩΞΨΖ[∴]⊥_‾αβχδεφγηιϕκλμνοπθρστυϖωξψζ";
        if (low >= 0x41 && low <= 0x7A) return letters[low - 0x41];
        switch (low) {
        case 0xA3: return 0x2264;
        case 0xA5: return 0x221E;
        case 0xAE: return 0x2192;
        case 0xB0: return 0xB0;
        case 0xB1: return 0xB1;
        case 0xB3: return 0x2265;
        case 0xB4: return 0xD7;
        case 0xB7: return 0x2022;
        case 0xB9: return 0x2260;
        case 0xBB: return 0x2248;
        case 0xC5: return 0x2295;
        case 0xCE: return 0x2208;
        case 0xD6: return 0x221A;
        case 0xE5: return 0x2211;
        case 0xF2: return 0x222B;
        case 0x2D: return 0x2212;
        default: return low < 0x80 ? low : 0x2022;
        }
    }
    return code == low ? code : 0x2022;
}

std::string letters(int number, const char16_t* alphabet, int size) {
    std::string text;
    const int repeat = std::min((number - 1) / size + 1, 20);
    for (int at = 0; number > 0 && at < repeat; ++at) text += utf8(alphabet[(number - 1) % size]);
    return text;
}

std::string roman(int number) {
    static constexpr std::pair<int, std::string_view> parts[]{{1000, "m"}, {900, "cm"}, {500, "d"}, {400, "cd"}, {100, "c"}, {90, "xc"},
        {50, "l"}, {40, "xl"}, {10, "x"}, {9, "ix"}, {5, "v"}, {4, "iv"}, {1, "i"}};
    if (number <= 0 || number >= 5000) return std::to_string(number);
    std::string text;
    for (const auto& [amount, sign] : parts) {
        for (; number >= amount; number -= amount) text += sign;
    }
    return text;
}

std::string upper(std::string text) {
    std::ranges::transform(text, text.begin(), [](char letter) { return letter >= 'a' && letter <= 'z' ? static_cast<char>(letter - 32) : letter; });
    return text;
}

std::string upperText(std::string_view text) {
    std::string result;
    for (std::size_t at = 0; at < text.size(); ++at) {
        const auto lead = static_cast<unsigned char>(text[at]);
        if (lead < 0x80 || at + 1 >= text.size() || (lead != 0xD0 && lead != 0xD1)) {
            result += lead >= 'a' && lead <= 'z' ? static_cast<char>(lead - 32) : text[at];
            continue;
        }
        char32_t code = (lead & 31u) << 6 | (static_cast<unsigned char>(text[++at]) & 63u);
        if (code >= 0x430 && code <= 0x44F) code -= 0x20;
        else if (code >= 0x450 && code <= 0x45F) code -= 0x50;
        result += utf8(code);
    }
    return result;
}

std::string numberText(int number, std::string_view format) {
    static constexpr char16_t latin[] = u"abcdefghijklmnopqrstuvwxyz";
    static constexpr char16_t russian[] = u"абвгдежзиклмнопрстуфхцчшщэюя";
    if (format == "lowerLetter") return letters(number, latin, 26);
    if (format == "upperLetter") return upper(letters(number, latin, 26));
    if (format == "lowerRoman") return roman(number);
    if (format == "upperRoman") return upper(roman(number));
    if (format == "russianLower") return letters(number, russian, 28);
    if (format == "russianUpper") return upperText(letters(number, russian, 28));
    if (format == "decimalZero" && number >= 0 && number < 10) return "0" + std::to_string(number);
    if (format == "none") return {};
    return std::to_string(number);
}

struct RunFormat {
    std::optional<bool> bold, italic, underline, strike, caps, smallCaps, hidden;
    std::optional<Script> script;
    std::optional<double> size;
    std::optional<std::string> font;
    std::optional<std::optional<std::uint32_t>> color, background;
    std::string style;

    void apply(const RunFormat& next) {
        const auto take = [](auto& own, const auto& other) { if (other) own = other; };
        take(bold, next.bold);
        take(italic, next.italic);
        take(underline, next.underline);
        take(strike, next.strike);
        take(caps, next.caps);
        take(smallCaps, next.smallCaps);
        take(hidden, next.hidden);
        take(script, next.script);
        take(size, next.size);
        take(font, next.font);
        take(color, next.color);
        take(background, next.background);
    }

    TextStyle text() const {
        TextStyle result;
        result.bold = bold.value_or(false);
        result.italic = italic.value_or(false);
        result.underline = underline.value_or(false);
        result.strike = strike.value_or(false);
        result.smallCaps = smallCaps.value_or(false);
        result.script = script.value_or(Script::None);
        result.sizePt = size.value_or(10);
        result.font = font.value_or("Times New Roman");
        if (color) result.color = *color;
        if (background) result.background = *background;
        return result;
    }
};

struct ParagraphFormat {
    std::optional<Align> align;
    std::optional<double> left, right, first, before, after, lineFactor, linePt, minimumLine;
    std::optional<std::optional<std::uint32_t>> background;
    std::optional<int> list, level, outline;
    std::optional<bool> breakBefore, keepNext, contextual, leaderTab;
    std::array<std::optional<Edge>, 4> edges;
    std::string style;

    void apply(const ParagraphFormat& next) {
        const auto take = [](auto& own, const auto& other) { if (other) own = other; };
        for (std::size_t side = 0; side < 4; ++side) take(edges[side], next.edges[side]);
        take(align, next.align);
        take(left, next.left);
        take(right, next.right);
        take(first, next.first);
        take(before, next.before);
        take(after, next.after);
        if (next.lineFactor || next.linePt || next.minimumLine) {
            minimumLine = next.minimumLine;
            lineFactor = next.lineFactor;
            linePt = next.linePt;
        }
        take(background, next.background);
        take(list, next.list);
        take(level, next.level);
        take(outline, next.outline);
        take(breakBefore, next.breakBefore);
        take(keepNext, next.keepNext);
        take(contextual, next.contextual);
        take(leaderTab, next.leaderTab);
    }
};

struct Borders {
    std::array<std::optional<Edge>, 4> outer;
    std::optional<Edge> insideRows, insideColumns;

    void apply(const Borders& next) {
        for (std::size_t side = 0; side < 4; ++side) if (next.outer[side]) outer[side] = next.outer[side];
        if (next.insideRows) insideRows = next.insideRows;
        if (next.insideColumns) insideColumns = next.insideColumns;
    }
};

struct Style {
    std::string parent, name, type;
    ParagraphFormat paragraph;
    RunFormat run;
    Borders borders;
    std::array<std::optional<double>, 4> padding;
};

struct Level {
    int start = 1;
    std::string format = "decimal", text;
    std::string font;
    ParagraphFormat paragraph;
};

struct Numbering {
    std::map<int, std::map<int, Level>> templates;
    std::map<int, int> lists;
    std::map<int, std::map<int, Level>> overrides;
    std::map<int, std::map<int, int>> restarts;
    std::map<int, std::array<int, 9>> counters;
    std::set<int> used;
};

struct Relation {
    std::string target;
    bool external = false;
};

using Relations = std::map<std::string, Relation, std::less<>>;

struct Part {
    std::string folder;
    Relations relations;
};

std::string resolvePath(std::string_view folder, std::string_view target) {
    std::string path = target.starts_with('/') ? std::string(target.substr(1)) : std::string(folder) + std::string(target);
    std::vector<std::string> parts;
    for (std::size_t at = 0; at <= path.size();) {
        const auto end = std::min(path.find('/', at), path.size());
        const auto part = path.substr(at, end - at);
        if (part == "..") {
            if (!parts.empty()) parts.pop_back();
        } else if (!part.empty() && part != ".") parts.push_back(part);
        at = end + 1;
    }
    std::string result;
    for (const auto& part : parts) result += (result.empty() ? "" : "/") + part;
    return result;
}

bool safeLink(std::string_view address) {
    const auto scheme = upper(std::string(address.substr(0, std::min<std::size_t>(address.size(), 8))));
    return scheme.starts_with("HTTP://") || scheme.starts_with("HTTPS://") || scheme.starts_with("MAILTO:") || scheme.starts_with("TEL:") || scheme.starts_with("#");
}

struct Field {
    std::string code, link;
    bool result = false, contents = false;
    Inline::Kind kind = Inline::Kind::Text;
    bool placed = false;
};

class Reader {
public:
    Reader(ZipReader archive, const ReadOptions& options) : archive_(std::move(archive)), options_(options) {}

    Document read() {
        const auto root = relations("");
        std::string main = "word/document.xml";
        for (const auto& [id, relation] : root) {
            if (!relation.external && relationType_[id].ends_with("/officeDocument")) main = resolvePath("", relation.target);
        }
        if (!archive_.find(main)) throw Failure{{"error.documents.not_docx", {}}};
        const auto document = xml(main);
        main_ = part(main);
        for (const auto& [id, relation] : main_.relations) {
            const auto& type = relationType_[id];
            if (relation.external) continue;
            const auto path = resolvePath(main_.folder, relation.target);
            if (type.ends_with("/theme")) readTheme(path);
            if (type.ends_with("/styles")) stylesPath_ = path;
            if (type.ends_with("/numbering")) numberingPath_ = path;
            if (type.ends_with("/settings")) readSettings(path);
            if (type.ends_with("/footnotes")) footnotesPath_ = path;
            if (type.ends_with("/endnotes")) endnotesPath_ = path;
        }
        readStyles();
        readNumbering();
        readProperties();
        current_ = &main_;
        const auto* body = document.child("body");
        if (!body) throw Failure{{"error.documents.not_docx", {}}};
        const auto* section = findSection(*body);
        if (section) readPage(*section);
        document_.text = defaults_.text();
        document_.blocks = blocks(*body);
        if (section) readHeaders(*section);
        return std::move(document_);
    }

private:
    void checkStop() const {
        if (options_.stop.stop_requested()) throw Failure{{std::string(formats::cancelledKey), {}}};
    }

    template<class Value>
    static Value take(Result<Value> result) {
        if (!result) throw Failure{result.error()};
        return std::move(*result);
    }

    XmlNode xml(std::string_view path) {
        const auto bytes = take(archive_.read(path, options_.maxXmlBytes, options_.stop));
        formats::XmlTreeOptions options;
        options.maxBytes = options_.maxXmlBytes;
        options.maxNodes = 5000000;
        options.reader.stop = options_.stop;
        return take(formats::parseXml(formats::ByteView(bytes), options));
    }

    Relations relations(std::string_view path) {
        const auto slash = path.rfind('/');
        const auto folder = slash == std::string_view::npos ? std::string_view{} : path.substr(0, slash + 1);
        const auto name = slash == std::string_view::npos ? path : path.substr(slash + 1);
        const auto file = std::string(folder) + "_rels/" + std::string(name) + ".rels";
        Relations result;
        relationType_.clear();
        if (!archive_.find(file)) return result;
        for (const auto& child : xml(file).children) {
            if (child.localName() != "Relationship") continue;
            const std::string id(value(&child, "Id"));
            result[id] = {std::string(value(&child, "Target")), value(&child, "TargetMode") == "External"};
            relationType_[id] = value(&child, "Type");
        }
        return result;
    }

    Part part(std::string_view path) {
        const auto slash = path.rfind('/');
        return {slash == std::string_view::npos ? std::string{} : std::string(path.substr(0, slash + 1)), relations(path)};
    }

    void readTheme(const std::string& path) {
        if (!archive_.find(path)) return;
        const auto theme = xml(path);
        const auto* elements = theme.child("themeElements");
        const auto* scheme = elements ? elements->child("fontScheme") : nullptr;
        const auto face = [&](std::string_view name) {
            const auto* font = scheme ? scheme->child(name) : nullptr;
            return std::string(value(font ? font->child("latin") : nullptr, "typeface"));
        };
        majorFont_ = face("majorFont");
        minorFont_ = face("minorFont");
    }

    void readSettings(const std::string& path) {
        if (!archive_.find(path)) return;
        const auto settings = xml(path);
        const auto* hyphens = settings.child("autoHyphenation");
        document_.hyphenation = hyphens && on(*hyphens);
    }

    static std::array<std::optional<double>, 4> margins(const XmlNode* node) {
        std::array<std::optional<double>, 4> result;
        if (!node) return result;
        const auto side = [&](std::string_view name, std::string_view other) {
            const auto* found = node->child(name);
            return twips(found ? found : node->child(other), "w");
        };
        result = {side("top", "top"), side("right", "end"), side("bottom", "bottom"), side("left", "start")};
        return result;
    }

    RunFormat runFormat(const XmlNode* node) {
        RunFormat result;
        if (!node) return result;
        for (const auto& child : node->children) {
            const auto name = child.localName();
            if (name == "b") result.bold = on(child);
            else if (name == "i") result.italic = on(child);
            else if (name == "u") result.underline = on(child);
            else if (name == "strike" || name == "dstrike") result.strike = on(child);
            else if (name == "caps") result.caps = on(child);
            else if (name == "smallCaps") result.smallCaps = on(child);
            else if (name == "vanish") result.hidden = on(child);
            else if (name == "color") result.color = color(value(&child));
            else if (name == "highlight") result.background = highlight(value(&child));
            else if (name == "shd") {
                if (const auto fill = color(value(&child, "fill"))) result.background = fill;
            } else if (name == "vertAlign") {
                const auto text = value(&child);
                result.script = text == "superscript" ? Script::Superscript : text == "subscript" ? Script::Subscript : Script::None;
            } else if (name == "sz") {
                if (const auto size = number(value(&child))) result.size = std::clamp(*size / 2, 1.0, 1638.0);
            } else if (name == "rStyle") result.style = value(&child);
            else if (name == "rFonts") {
                const auto theme = value(&child, "asciiTheme");
                auto font = std::string(theme.starts_with("major") ? majorFont_ : theme.starts_with("minor") ? minorFont_ : value(&child, "ascii"));
                if (font.empty()) font = value(&child, "hAnsi");
                if (!font.empty()) result.font = font;
            }
        }
        return result;
    }

    static ParagraphFormat paragraphFormat(const XmlNode* node) {
        ParagraphFormat result;
        if (!node) return result;
        for (const auto& child : node->children) {
            const auto name = child.localName();
            if (name == "pStyle") result.style = value(&child);
            else if (name == "jc") {
                const auto text = value(&child);
                result.align = text == "center" ? Align::Center : text == "right" || text == "end" ? Align::End :
                    text == "both" || text == "distribute" ? Align::Justify : Align::Start;
            } else if (name == "ind") {
                result.left = twips(&child, value(&child, "start").empty() ? "left" : "start");
                result.right = twips(&child, value(&child, "end").empty() ? "right" : "end");
                result.first = twips(&child, "firstLine");
                if (const auto hanging = twips(&child, "hanging")) result.first = -*hanging;
            } else if (name == "spacing") {
                result.before = twips(&child, "before");
                result.after = twips(&child, "after");
                if (const auto line = twips(&child, "line")) {
                    if (value(&child, "lineRule") == "atLeast") result.minimumLine = std::abs(*line);
                    else if (value(&child, "lineRule") == "exact") result.linePt = std::abs(*line);
                    else result.lineFactor = std::abs(*line) / 12;
                }
            } else if (name == "shd") result.background = color(value(&child, "fill"));
            else if (name == "pBdr") result.edges = borders(&child).outer;
            else if (name == "outlineLvl") result.outline = integer(value(&child), 9);
            else if (name == "pageBreakBefore") result.breakBefore = on(child);
            else if (name == "keepNext") result.keepNext = on(child);
            else if (name == "contextualSpacing") result.contextual = on(child);
            else if (name == "numPr") {
                if (const auto* id = child.child("numId")) result.list = integer(value(id), 0);
                if (const auto* level = child.child("ilvl")) result.level = std::clamp(integer(value(level), 0), 0, 8);
            } else if (name == "tabs") {
                for (const auto& tab : child.children) {
                    if (value(&tab) == "right" || value(&tab) == "end") result.leaderTab = !value(&tab, "leader").empty() && value(&tab, "leader") != "none";
                }
            }
        }
        return result;
    }

    static Borders borders(const XmlNode* node) {
        Borders result;
        if (!node) return result;
        for (const auto& child : node->children) {
            const auto name = child.localName();
            const auto kind = value(&child);
            Edge edge;
            if (kind != "nil" && kind != "none" && !kind.empty()) {
                edge.widthPt = std::clamp(number(value(&child, "sz")).value_or(4) / 8, 0.25, 12.0);
                edge.spacePt = std::clamp(number(value(&child, "space")).value_or(0), 0.0, 31.0);
                edge.color = color(value(&child, "color")).value_or(0);
            }
            if (name == "top") result.outer[0] = edge;
            else if (name == "right" || name == "end") result.outer[1] = edge;
            else if (name == "bottom") result.outer[2] = edge;
            else if (name == "left" || name == "start") result.outer[3] = edge;
            else if (name == "insideH") result.insideRows = edge;
            else if (name == "insideV") result.insideColumns = edge;
        }
        return result;
    }

    void readStyles() {
        if (stylesPath_.empty() || !archive_.find(stylesPath_)) return;
        const auto root = xml(stylesPath_);
        for (const auto& child : root.children) {
            if (child.localName() == "docDefaults") {
                const auto* run = child.child("rPrDefault");
                const auto* paragraph = child.child("pPrDefault");
                if (run) {
                    defaults_.apply(runFormat(run->child("rPr")));
                    const auto* properties = run->child("rPr");
                    if (document_.language.empty()) document_.language = value(properties ? properties->child("lang") : nullptr);
                }
                if (paragraph) paragraphDefaults_.apply(paragraphFormat(paragraph->child("pPr")));
            } else if (child.localName() == "style") {
                Style style;
                style.type = value(&child, "type");
                style.name = value(child.child("name"));
                style.parent = value(child.child("basedOn"));
                style.run = runFormat(child.child("rPr"));
                style.paragraph = paragraphFormat(child.child("pPr"));
                const auto* table = child.child("tblPr");
                style.borders = borders(table ? table->child("tblBorders") : nullptr);
                style.padding = margins(table ? table->child("tblCellMar") : nullptr);
                const std::string id(value(&child, "styleId"));
                if (style.type == "paragraph" && (value(&child, "default") == "1" || value(&child, "default") == "true")) defaultStyle_ = id;
                styles_[id] = std::move(style);
            }
        }
    }

    std::vector<const Style*> chain(const std::string& id) const {
        std::vector<const Style*> result;
        for (auto found = styles_.find(id); found != styles_.end() && result.size() < 32; found = styles_.find(found->second.parent)) {
            if (std::ranges::find(result, &found->second) != result.end()) break;
            result.push_back(&found->second);
        }
        std::ranges::reverse(result);
        return result;
    }

    Level level(const XmlNode& node) {
        Level result;
        result.start = integer(value(node.child("start")), 1);
        if (const auto* format = node.child("numFmt")) result.format = value(format);
        result.text = value(node.child("lvlText"));
        result.font = runFormat(node.child("rPr")).font.value_or("");
        result.paragraph = paragraphFormat(node.child("pPr"));
        return result;
    }

    void readNumbering() {
        if (numberingPath_.empty() || !archive_.find(numberingPath_)) return;
        const auto root = xml(numberingPath_);
        for (const auto& child : root.children) {
            if (child.localName() == "abstractNum") {
                auto& levels = numbering_.templates[integer(value(&child, "abstractNumId"), 0)];
                for (const auto& item : child.children) {
                    if (item.localName() == "lvl") levels[std::clamp(integer(value(&item, "ilvl"), 0), 0, 8)] = level(item);
                }
            } else if (child.localName() == "num") {
                const int id = integer(value(&child, "numId"), 0);
                numbering_.lists[id] = integer(value(child.child("abstractNumId")), 0);
                for (const auto& item : child.children) {
                    if (item.localName() != "lvlOverride") continue;
                    const int at = std::clamp(integer(value(&item, "ilvl"), 0), 0, 8);
                    if (const auto* start = item.child("startOverride")) numbering_.restarts[id][at] = integer(value(start), 1);
                    if (const auto* own = item.child("lvl")) numbering_.overrides[id][at] = level(*own);
                }
            }
        }
    }

    const Level* findLevel(int list, int at) const {
        if (const auto own = numbering_.overrides.find(list); own != numbering_.overrides.end()) {
            if (const auto found = own->second.find(at); found != own->second.end()) return &found->second;
        }
        const auto kind = numbering_.lists.find(list);
        if (kind == numbering_.lists.end()) return nullptr;
        const auto levels = numbering_.templates.find(kind->second);
        if (levels == numbering_.templates.end()) return nullptr;
        const auto found = levels->second.find(at);
        return found == levels->second.end() ? nullptr : &found->second;
    }

    std::optional<ListItem> listItem(int list, int at) {
        const auto* own = findLevel(list, at);
        if (!own) return {};
        const int kind = numbering_.lists[list];
        auto [counters, fresh] = numbering_.counters.try_emplace(kind);
        if (fresh) counters->second.fill(INT_MIN);
        if (numbering_.used.insert(list).second) {
            for (const auto& [restarted, start] : numbering_.restarts[list]) {
                if (start > INT_MIN + 1) counters->second[restarted] = INT_MIN;
                starts_[{kind, restarted}] = start;
            }
        }
        const auto start = [&](int which) {
            const auto forced = starts_.find({kind, which});
            const auto* other = findLevel(list, which);
            return forced != starts_.end() ? forced->second : other ? other->start : 1;
        };
        auto& counter = counters->second[at];
        counter = counter == INT_MIN ? start(at) : counter + 1;
        for (int deeper = at + 1; deeper < 9; ++deeper) counters->second[deeper] = INT_MIN;

        ListItem item;
        item.level = at;
        item.list = static_cast<std::uint32_t>(kind);
        item.ordered = own->format != "bullet" && own->format != "none";
        item.number = counter;
        if (own->format == "bullet") {
            for (std::size_t position = 0; position < own->text.size();) {
                const auto lead = static_cast<unsigned char>(own->text[position]);
                const std::size_t length = lead < 0x80 ? 1 : lead < 0xE0 ? 2 : lead < 0xF0 ? 3 : 4;
                if (length == 3 && position + 2 < own->text.size()) {
                    const char32_t code = (lead & 15u) << 12 | (static_cast<unsigned char>(own->text[position + 1]) & 63u) << 6 |
                        (static_cast<unsigned char>(own->text[position + 2]) & 63u);
                    item.marker += utf8(symbolCharacter(code, own->font));
                } else if (own->text == "o") item.marker = "\xE2\x97\xA6";
                else item.marker += own->text.substr(position, length);
                position += length;
            }
            if (item.marker.empty()) item.marker = "\xE2\x80\xA2";
            return item;
        }
        for (std::size_t position = 0; position < own->text.size(); ++position) {
            const char letter = own->text[position];
            const char digit = letter == '%' && position + 1 < own->text.size() ? own->text[position + 1] : '\0';
            if (digit < '1' || digit > '9') {
                item.marker += letter;
                continue;
            }
            ++position;
            const int which = digit - '1';
            const auto* other = findLevel(list, which);
            const int current = counters->second[which] == INT_MIN ? start(which) : counters->second[which];
            item.marker += numberText(current, other ? std::string_view(other->format) : std::string_view("decimal"));
        }
        return item;
    }

    void readProperties() {
        if (!archive_.find("docProps/core.xml")) return;
        const auto root = xml("docProps/core.xml");
        const auto text = [&](std::string_view name) {
            const auto* found = root.child(name);
            return found ? found->textContent() : std::string{};
        };
        document_.title = text("title");
        document_.author = text("creator");
        if (const auto language = text("language"); !language.empty()) document_.language = language;
    }

    static const XmlNode* findSection(const XmlNode& body) {
        return body.child("sectPr");
    }

    void readPage(const XmlNode& section) {
        auto& page = document_.page;
        const auto* size = section.child("pgSz");
        const auto* margins = section.child("pgMar");
        const auto limit = [](std::optional<double> amount, double fallback, double low, double high) { return std::clamp(amount.value_or(fallback), low, high); };
        const auto absolute = [](const XmlNode* node, std::string_view name) -> std::optional<double> {
            const auto amount = twips(node, name);
            return amount ? std::optional(std::abs(*amount)) : std::nullopt;
        };
        page.widthPt = limit(twips(size, "w"), page.widthPt, 72, 4000);
        page.heightPt = limit(twips(size, "h"), page.heightPt, 72, 4000);
        page.topPt = limit(absolute(margins, "top"), page.topPt, 0, page.heightPt * 0.45);
        page.bottomPt = limit(absolute(margins, "bottom"), page.bottomPt, 0, page.heightPt * 0.45);
        page.leftPt = limit(twips(margins, "left"), page.leftPt, 0, page.widthPt * 0.45);
        page.headerPt = limit(twips(margins, "header"), page.headerPt, 0, page.heightPt / 3);
        page.footerPt = limit(twips(margins, "footer"), page.footerPt, 0, page.heightPt / 3);
        const auto* first = section.child("titlePg");
        page.ownFirst = first && on(*first);
        if (const auto start = number(value(section.child("pgNumType"), "start"))) page.firstNumber = static_cast<int>(std::clamp(*start, 0.0, 1e6));
        page.rightPt = limit(twips(margins, "right"), page.rightPt, 0, page.widthPt * 0.45);
    }

    void readHeaders(const XmlNode& section) {
        for (const auto& child : section.children) {
            const auto name = child.localName();
            const auto type = value(&child, "type");
            if ((name != "headerReference" && name != "footerReference") || (type != "default" && (type != "first" || !document_.page.ownFirst))) continue;
            const auto relation = main_.relations.find(value(&child, "id"));
            if (relation == main_.relations.end()) continue;
            const auto path = resolvePath(main_.folder, relation->second.target);
            if (!archive_.find(path)) continue;
            const auto own = part(path);
            current_ = &own;
            auto& place = type == "first" ? (name == "headerReference" ? document_.firstHeader : document_.firstFooter) :
                (name == "headerReference" ? document_.header : document_.footer);
            place = blocks(xml(path));
            current_ = &main_;
        }
    }

    std::vector<Block> blocks(const XmlNode& parent, const ParagraphFormat* tableParagraph = nullptr) {
        std::vector<Block> result;
        std::string previousStyle;
        bool previousContextual = false;
        addBlocks(parent, result, tableParagraph, previousStyle, previousContextual);
        return result;
    }

    void addBlocks(const XmlNode& parent, std::vector<Block>& result, const ParagraphFormat* tableParagraph, std::string& previousStyle, bool& previousContextual) {
        for (const auto& child : parent.children) {
            const auto name = child.localName();
            if (name == "p") {
                checkStop();
                addParagraph(child, result, tableParagraph, previousStyle, previousContextual);
            } else if (name == "tbl") {
                result.push_back(table(child));
                previousStyle.clear();
            } else if (name == "sdt") {
                if (const auto* content = child.child("sdtContent")) addBlocks(*content, result, tableParagraph, previousStyle, previousContextual);
            } else if (name == "ins" || name == "moveTo" || name == "customXml" || name == "smartTag") {
                addBlocks(child, result, tableParagraph, previousStyle, previousContextual);
            } else if (name == "altChunk") document_.notice("notice.documents.embedded_part");
            else if (name == "oMathPara" || name == "oMath") {
                Block block;
                addMath(child, block.content, defaults_);
                result.push_back(std::move(block));
            }
        }
    }

    static int headingLevel(const std::vector<const Style*>& styles, const ParagraphFormat& format) {
        if (format.outline && *format.outline >= 0 && *format.outline < 6) return *format.outline + 1;
        for (const auto* style : styles) {
            const auto name = upper(style->name);
            if (name == "TITLE") return 1;
            if (name.starts_with("HEADING ") && name.size() == 9 && name[8] >= '1' && name[8] <= '9') return std::min(name[8] - '0', 6);
        }
        return 0;
    }

    void addParagraph(const XmlNode& node, std::vector<Block>& result, const ParagraphFormat* tableParagraph, std::string& previousStyle, bool& previousContextual) {
        const auto* properties = node.child("pPr");
        const auto direct = paragraphFormat(properties);
        const auto styleId = direct.style.empty() || !styles_.contains(direct.style) ? defaultStyle_ : direct.style;
        const auto styles = chain(styleId);
        auto format = paragraphDefaults_;
        auto run = defaults_;
        if (tableParagraph) format.apply(*tableParagraph);
        for (const auto* style : styles) {
            format.apply(style->paragraph);
            run.apply(style->run);
        }
        const int list = direct.list.value_or(format.list.value_or(0));
        const int level = direct.level.value_or(format.level.value_or(0));
        Block block;
        if (list > 0) {
            if (const auto* own = findLevel(list, level)) {
                auto indents = own->paragraph;
                indents.style.clear();
                if (direct.list || !format.left) format.apply(indents);
                block.item = listItem(list, level);
            }
        }
        format.apply(direct);
        block.level = headingLevel(styles, format);
        block.kind = block.level ? Block::Kind::Heading : Block::Kind::Paragraph;
        block.align = format.align.value_or(Align::Start);
        block.leftPt = std::clamp(format.left.value_or(0), -200.0, 1000.0);
        block.rightPt = std::clamp(format.right.value_or(0), -200.0, 1000.0);
        block.firstPt = std::clamp(format.first.value_or(0), -1000.0, 1000.0);
        block.beforePt = std::clamp(format.before.value_or(0), 0.0, 1584.0);
        block.afterPt = std::clamp(format.after.value_or(0), 0.0, 1584.0);
        block.lineFactor = std::clamp(format.lineFactor.value_or(1), 0.1, 20.0);
        block.linePt = std::clamp(format.linePt.value_or(0), 0.0, 1584.0);
        for (std::size_t side = 0; side < 4; ++side) block.edges[side] = format.edges[side].value_or(Edge{});
        block.minimumLinePt = std::clamp(format.minimumLine.value_or(0), 0.0, 1584.0);
        if (format.background) block.background = *format.background;
        block.pageBreakBefore = format.breakBefore.value_or(false);
        block.keepWithNext = format.keepNext.value_or(false);
        const bool contextual = format.contextual.value_or(false);
        if (previousStyle == styleId && !result.empty()) {
            if (contextual) block.beforePt = 0;
            if (previousContextual) result.back().afterPt = 0;
        }
        previousStyle = styleId;
        previousContextual = contextual;

        floating_.push_back({});
        const auto fields = fields_.size();
        inlines(node, block.content, run, {});
        if (current_ != &main_) fields_.resize(std::min(fields_.size(), fields));
        auto floating = std::move(floating_.back());
        floating_.pop_back();
        if (format.leaderTab.value_or(false)) {
            block.leaderTab = std::ranges::any_of(block.content, [](const Inline& part) { return part.text.find('\t') != std::string::npos; });
        }
        if (std::ranges::all_of(block.content, [](const Inline& part) { return part.kind == Inline::Kind::Math || part.kind == Inline::Kind::Anchor; })) {
            for (auto& part : block.content) {
                if (part.kind == Inline::Kind::Math && !part.mathml.starts_with("<math displaystyle")) part.mathml.insert(5, " displaystyle=\"true\"");
            }
        }
        if (block.content.empty()) {
            auto mark = run;
            if (properties) mark.apply(runFormat(properties->child("rPr")));
            Inline empty;
            empty.style = mark.text();
            block.content.push_back(std::move(empty));
        }
        const auto* section = properties ? properties->child("sectPr") : nullptr;
        const bool newPage = section && value(section->child("type")) != "continuous";
        const auto* size = section ? section->child("pgSz") : nullptr;
        if (size && std::abs(twips(size, "w").value_or(document_.page.widthPt) - document_.page.widthPt) > 5) document_.notice("notice.documents.page_sizes");
        result.push_back(std::move(block));
        for (auto& extra : floating) result.push_back(std::move(extra));
        if (newPage) {
            Block pause;
            pause.content.push_back({});
            pause.content.back().kind = Inline::Kind::PageBreak;
            result.push_back(std::move(pause));
        }
    }

    void add(std::vector<Inline>& content, Inline::Kind kind, std::string text, const TextStyle& style, const std::string& link) {
        if (!content.empty() && kind == Inline::Kind::Text) {
            auto& last = content.back();
            if (last.kind == kind && last.style == style && last.link == link) {
                last.text += text;
                return;
            }
        }
        Inline part;
        part.kind = kind;
        part.text = std::move(text);
        part.style = style;
        part.link = link;
        content.push_back(std::move(part));
    }

    bool shown() const {
        return std::ranges::all_of(fields_, [](const Field& field) { return field.result; });
    }

    std::string fieldLink(const std::string& link) const {
        for (auto field = fields_.rbegin(); field != fields_.rend(); ++field) if (!field->link.empty()) return field->link;
        return link;
    }

    static void parseField(Field& field) {
        const auto trimmed = field.code.find_first_not_of(" \t\r\n");
        const auto code = trimmed == std::string::npos ? std::string{} : field.code.substr(trimmed);
        const auto command = upper(code.substr(0, code.find_first_of(" \\\t")));
        if (command == "PAGE") field.kind = Inline::Kind::PageNumber;
        if (command == "NUMPAGES" || command == "SECTIONPAGES") field.kind = Inline::Kind::PageCount;
        field.contents = command == "TOC";
        if (command != "HYPERLINK") return;
        const auto open = code.find('"');
        const auto close = open == std::string::npos ? open : code.find('"', open + 1);
        if (close == std::string::npos) return;
        const auto target = code.substr(open + 1, close - open - 1);
        const auto local = code.find("\\l");
        const auto address = local != std::string::npos && local < open ? "#" + target : target;
        if (safeLink(address)) field.link = address;
    }

    void inlines(const XmlNode& parent, std::vector<Inline>& content, const RunFormat& base, const std::string& link) {
        for (const auto& child : parent.children) {
            if (child.kind != XmlNode::Kind::Element) continue;
            const auto name = child.localName();
            if (name == "r") addRun(child, content, base, link);
            else if (name == "hyperlink") {
                std::string address;
                const auto id = value(&child, "id");
                if (const auto found = current_->relations.find(id); !id.empty() && found != current_->relations.end()) address = found->second.target;
                if (const auto anchor = value(&child, "anchor"); !anchor.empty()) address += "#" + std::string(anchor);
                inlines(child, content, base, safeLink(address) ? address : link);
            } else if (name == "fldSimple") {
                Field field;
                field.code = value(&child, "instr");
                parseField(field);
                if (field.kind != Inline::Kind::Text) add(content, field.kind, {}, base.text(), link);
                else inlines(child, content, base, field.link.empty() ? link : field.link);
            } else if (name == "ins" || name == "moveTo" || name == "smartTag" || name == "customXml" || name == "dir" || name == "bdo") {
                inlines(child, content, base, link);
            } else if (name == "sdt") {
                if (const auto* inner = child.child("sdtContent")) inlines(*inner, content, base, link);
            } else if (name == "oMath" || name == "oMathPara") addMath(child, content, base);
            else if (name == "bookmarkStart") {
                const auto mark = value(&child, "name");
                if (!mark.empty() && mark != "_GoBack") add(content, Inline::Kind::Anchor, std::string(mark), {}, {});
            }
        }
    }

    void mathSizes(const XmlNode& node, std::map<double, std::size_t>& sizes, double usual) {
        if (node.localName() != "r") {
            for (const auto& child : node.children) mathSizes(child, sizes, usual);
            return;
        }
        double size = usual;
        std::size_t letters = 0;
        for (const auto& child : node.children) {
            if (child.localName() == "t") letters += child.textContent().size();
            else if (child.localName() == "rPr" && child.child("sz")) size = runFormat(&child).size.value_or(usual);
        }
        sizes[size] += letters;
    }

    void addMath(const XmlNode& node, std::vector<Inline>& content, const RunFormat& base) {
        const auto formula = readOfficeMath(node, node.localName() == "oMathPara");
        Inline part;
        part.kind = Inline::Kind::Math;
        part.text = formula.text;
        part.mathml = formula.mathml;
        part.style = base.text();
        std::map<double, std::size_t> sizes;
        mathSizes(node, sizes, part.style.sizePt);
        const auto common = std::ranges::max_element(sizes, {}, [](const auto& size) { return size.second; });
        if (common != sizes.end() && common->second > 0) part.style.sizePt = common->first;
        content.push_back(std::move(part));
    }

    void addRun(const XmlNode& node, std::vector<Inline>& content, const RunFormat& base, const std::string& link) {
        auto format = base;
        const auto direct = runFormat(node.child("rPr"));
        const bool contents = std::ranges::any_of(fields_, &Field::contents);
        for (const auto* style : chain(direct.style)) if (!contents || upper(style->name) != "HYPERLINK") format.apply(style->run);
        format.apply(direct);
        const auto style = format.text();
        const bool hidden = format.hidden.value_or(false);
        for (const auto& child : node.children) {
            const auto name = child.localName();
            if (name == "fldChar") {
                const auto type = value(&child, "fldCharType");
                if (type == "begin" && fields_.size() < 64) fields_.push_back({});
                else if (type == "separate" && !fields_.empty()) {
                    parseField(fields_.back());
                    fields_.back().result = true;
                } else if (type == "end" && !fields_.empty()) {
                    if (!fields_.back().result) parseField(fields_.back());
                    const auto kind = fields_.back().kind;
                    fields_.pop_back();
                    if (kind != Inline::Kind::Text && shown() && !hidden) add(content, kind, {}, style, link);
                }
                continue;
            }
            if (name == "instrText") {
                if (!fields_.empty() && !fields_.back().result && fields_.back().code.size() < 4096) fields_.back().code += child.textContent();
                continue;
            }
            if (hidden || !shown() || (!fields_.empty() && fields_.back().kind != Inline::Kind::Text)) continue;
            const auto address = fieldLink(link);
            if (name == "t") {
                auto text = child.textContent();
                if (format.caps.value_or(false)) text = upperText(text);
                if (style.font == "Symbol" || style.font.starts_with("Wingdings")) text = symbols(text, style.font);
                add(content, Inline::Kind::Text, std::move(text), style, address);
            } else if (name == "tab" || name == "ptab") add(content, Inline::Kind::Text, "\t", style, address);
            else if (name == "noBreakHyphen") add(content, Inline::Kind::Text, "\xE2\x80\x91", style, address);
            else if (name == "softHyphen") add(content, Inline::Kind::Text, "\xC2\xAD", style, address);
            else if (name == "cr") add(content, Inline::Kind::LineBreak, {}, style, {});
            else if (name == "br") add(content, value(&child, "type") == "page" ? Inline::Kind::PageBreak : Inline::Kind::LineBreak, {}, style, {});
            else if (name == "sym") {
                std::uint32_t code = 0;
                const auto text = value(&child, "char");
                std::from_chars(text.data(), text.data() + text.size(), code, 16);
                if (code >= 0x20 && code < 0xFFFF) add(content, Inline::Kind::Text, utf8(symbolCharacter(code, value(&child, "font"))), style, address);
            } else if (name == "footnoteReference") addNote(child, footnotesPath_, content, style);
            else if (name == "endnoteReference") addNote(child, endnotesPath_, content, style);
            else if (name == "drawing" || name == "pict" || name == "object") addDrawing(child, content, address);
            else if (name == "AlternateContent") {
                const auto* choice = child.child("Choice");
                if (!choice) choice = child.child("Fallback");
                if (choice) for (const auto& inner : choice->children) addDrawing(inner, content, address);
            }
        }
    }

    static std::string symbols(std::string_view text, std::string_view font) {
        std::string result;
        for (std::size_t at = 0; at < text.size();) {
            const auto lead = static_cast<unsigned char>(text[at]);
            if (lead < 0x80) {
                result += utf8(symbolCharacter(lead, font));
                ++at;
            } else if ((lead & 0xF0) == 0xE0 && at + 2 < text.size()) {
                result += utf8(symbolCharacter((lead & 15u) << 12 | (static_cast<unsigned char>(text[at + 1]) & 63u) << 6 |
                    (static_cast<unsigned char>(text[at + 2]) & 63u), font));
                at += 3;
            } else result += text[at++];
        }
        return result;
    }

    void addNote(const XmlNode& node, const std::string& path, std::vector<Inline>& content, const TextStyle& style) {
        if (path.empty() || !archive_.find(path) || insideNote_) return;
        auto& notes = notes_[path];
        if (!notes.loaded) {
            notes.loaded = true;
            notes.part = part(path);
            notes.root = xml(path);
        }
        const auto id = value(&node, "id");
        for (const auto& note : notes.root.children) {
            if (value(&note, "id") != id || !value(&note, "type").empty()) continue;
            const auto* previous = current_;
            auto fields = std::exchange(fields_, {});
            current_ = &notes.part;
            insideNote_ = true;
            auto body = blocks(note);
            insideNote_ = false;
            current_ = previous;
            fields_ = std::move(fields);
            document_.notes.push_back(std::move(body));
            Inline part;
            part.kind = Inline::Kind::Note;
            part.style = style;
            part.index = document_.notes.size() - 1;
            content.push_back(std::move(part));
            return;
        }
    }

    void addDrawing(const XmlNode& node, std::vector<Inline>& content, const std::string& link) {
        double width = 0, height = 0;
        std::string description;
        drawing(node, content, link, width, height, description);
    }

    static double cssLength(std::string_view style, std::string_view name) {
        for (std::size_t at = 0; at < style.size();) {
            const auto end = std::min(style.find(';', at), style.size());
            const auto entry = style.substr(at, end - at);
            if (entry.starts_with(name) && entry.substr(name.size()).starts_with(':')) {
                const auto text = entry.substr(name.size() + 1);
                const auto amount = number(text).value_or(0);
                return text.ends_with("in") ? amount * 72 : text.ends_with("cm") ? amount * 72 / 2.54 : text.ends_with("mm") ? amount * 72 / 25.4 : text.ends_with("px") ? amount * 0.75 : amount;
            }
            at = end + 1;
        }
        return 0;
    }

    void drawing(const XmlNode& node, std::vector<Inline>& content, const std::string& link, double& width, double& height, std::string& description) {
        const auto name = node.localName();
        if (name == "extent" || (name == "ext" && !value(&node, "cx").empty() && width == 0)) {
            width = number(value(&node, "cx")).value_or(0) / 12700;
            height = number(value(&node, "cy")).value_or(0) / 12700;
        } else if (name == "docPr") description = value(&node, "descr");
        else if (name == "txbxContent") {
            if (floating_.empty()) return;
            auto inner = blocks(node);
            for (auto& block : inner) floating_.back().push_back(std::move(block));
            document_.notice("notice.documents.text_boxes");
            return;
        } else if (name == "chart" || name == "relIds") document_.notice("notice.documents.charts");
        else if (name == "blip") addPicture(value(&node, "embed"), content, link, width, height, description);
        else if (name == "imagedata") {
            const auto id = std::ranges::find_if(node.attributes, [](const auto& attribute) { return attribute.name == "r:id"; });
            addPicture(id == node.attributes.end() ? value(&node, "id") : std::string_view(id->value), content, link, width, height, description);
        } else if (name == "shape" || name == "rect") {
            const auto style = value(&node, "style");
            width = cssLength(style, "width");
            height = cssLength(style, "height");
        } else if (name == "Fallback") return;
        for (const auto& child : node.children) {
            if (child.kind != XmlNode::Kind::Element) continue;
            if (name == "wgp" || name == "grpSp" || name == "group") {
                double ownWidth = 0, ownHeight = 0;
                drawing(child, content, link, ownWidth, ownHeight, description);
            } else drawing(child, content, link, width, height, description);
        }
    }

    void addPicture(std::string_view id, std::vector<Inline>& content, const std::string& link, double width, double height, const std::string& description) {
        const auto relation = current_->relations.find(id);
        if (relation == current_->relations.end()) return;
        if (relation->second.external) {
            document_.notice("notice.documents.external_picture");
            return;
        }
        const auto path = resolvePath(current_->folder, relation->second.target);
        auto known = pictures_.find(path);
        if (known == pictures_.end()) {
            const auto* entry = archive_.find(path);
            if (!entry) return;
            if (entry->size > options_.maxPictureBytes || pictureBytes_ + entry->size > options_.maxPicturesBytes) {
                document_.notice("notice.documents.large_picture", path);
                return;
            }
            auto bytes = archive_.read(*entry, options_.maxPictureBytes, options_.stop);
            if (!bytes) {
                if (bytes.cancelled()) throw Failure{bytes.error()};
                document_.notice("notice.documents.broken_picture", path);
                return;
            }
            pictureBytes_ += bytes->size();
            const auto type = pictureType(*bytes);
            if (type.empty()) {
                document_.notice("notice.documents.broken_picture", path);
                return;
            }
            const auto index = document_.addPicture({path.substr(path.rfind('/') + 1), type, std::move(*bytes)});
            known = pictures_.emplace(path, index).first;
        }
        Inline part;
        part.kind = Inline::Kind::Image;
        part.index = known->second;
        part.text = description;
        part.link = link;
        part.widthPt = std::clamp(width, 0.0, 4000.0);
        part.heightPt = std::clamp(height, 0.0, 4000.0);
        content.push_back(std::move(part));
    }

    Block table(const XmlNode& node) {
        Block block;
        block.kind = Block::Kind::Table;
        block.afterPt = 0;
        const auto* properties = node.child("tblPr");
        Borders edges;
        ParagraphFormat paragraph;
        std::array<double, 4> padding{0, 5.4, 0, 5.4};
        const auto pad = [](std::array<double, 4>& own, const std::array<std::optional<double>, 4>& next) {
            for (std::size_t side = 0; side < 4; ++side) own[side] = std::clamp(next[side].value_or(own[side]), 0.0, 200.0);
        };
        for (const auto* style : chain(std::string(value(properties ? properties->child("tblStyle") : nullptr)))) {
            edges.apply(style->borders);
            pad(padding, style->padding);
            paragraph.apply(style->paragraph);
        }
        edges.apply(borders(properties ? properties->child("tblBorders") : nullptr));
        pad(padding, margins(properties ? properties->child("tblCellMar") : nullptr));
        const auto align = value(properties ? properties->child("jc") : nullptr);
        block.align = align == "center" ? Align::Center : align == "right" || align == "end" ? Align::End : Align::Start;
        block.leftPt = std::clamp(twips(properties ? properties->child("tblInd") : nullptr, "w").value_or(0), -100.0, 1000.0);
        if (const auto* grid = node.child("tblGrid")) {
            for (const auto& column : grid->children) {
                if (column.localName() == "gridCol" && block.columnsPt.size() < 1024) block.columnsPt.push_back(std::clamp(twips(&column, "w").value_or(0), 0.0, 4000.0));
            }
        }
        std::map<int, std::pair<std::size_t, std::size_t>> merged;
        std::vector<const XmlNode*> rows;
        collect(node, "tr", rows);
        for (std::size_t at = 0; at < rows.size(); ++at) {
            checkStop();
            const auto* rowProperties = rows[at]->child("trPr");
            if (rowProperties && rowProperties->child("del")) continue;
            Row row;
            const auto* header = rowProperties ? rowProperties->child("tblHeader") : nullptr;
            row.header = header && on(*header);
            row.heightPt = std::clamp(twips(rowProperties ? rowProperties->child("trHeight") : nullptr, "val").value_or(0), 0.0, 1584.0);
            int column = std::clamp(integer(value(rowProperties ? rowProperties->child("gridBefore") : nullptr), 0), 0, 1024);
            if (column > 0) {
                Cell gap;
                gap.columns = column;
                row.cells.push_back(std::move(gap));
            }
            std::vector<const XmlNode*> cells;
            collect(*rows[at], "tc", cells);
            for (const auto* source : cells) {
                const auto* cellProperties = source->child("tcPr");
                Cell cell;
                cell.columns = std::clamp(integer(value(cellProperties ? cellProperties->child("gridSpan") : nullptr), 1), 1, 1024);
                const auto* merge = cellProperties ? cellProperties->child("vMerge") : nullptr;
                const auto start = merged.find(column);
                if (merge && value(merge) != "restart" && start != merged.end()) {
                    ++block.rows[start->second.first].cells[start->second.second].rows;
                    column += cell.columns;
                    continue;
                }
                if (merge) merged[column] = {block.rows.size(), row.cells.size()};
                else merged.erase(column);
                if (const auto* shade = cellProperties ? cellProperties->child("shd") : nullptr) cell.background = color(value(shade, "fill"));
                const auto vertical = value(cellProperties ? cellProperties->child("vAlign") : nullptr);
                cell.vertical = vertical == "center" ? Align::Center : vertical == "bottom" ? Align::End : Align::Start;
                const auto direct = borders(cellProperties ? cellProperties->child("tcBorders") : nullptr);
                const bool first = at == 0, last = at + 1 == rows.size(), leftmost = column == 0, rightmost = source == cells.back();
                const Edge none;
                cell.edges[0] = direct.outer[0].value_or((first ? edges.outer[0] : edges.insideRows).value_or(none));
                cell.edges[1] = direct.outer[1].value_or((rightmost ? edges.outer[1] : edges.insideColumns).value_or(none));
                cell.edges[2] = direct.outer[2].value_or((last ? edges.outer[2] : edges.insideRows).value_or(none));
                cell.edges[3] = direct.outer[3].value_or((leftmost ? edges.outer[3] : edges.insideColumns).value_or(none));
                cell.paddingPt = padding;
                pad(cell.paddingPt, margins(cellProperties ? cellProperties->child("tcMar") : nullptr));
                cell.blocks = blocks(*source, &paragraph);
                column += cell.columns;
                row.cells.push_back(std::move(cell));
            }
            block.rows.push_back(std::move(row));
        }
        return block;
    }

    static void collect(const XmlNode& parent, std::string_view name, std::vector<const XmlNode*>& found) {
        for (const auto& child : parent.children) {
            const auto own = child.localName();
            if (own == name) found.push_back(&child);
            else if (own == "sdt" || own == "sdtContent" || own == "ins" || own == "customXml") collect(child, name, found);
        }
    }

    struct Notes {
        bool loaded = false;
        Part part;
        XmlNode root;
    };

    ZipReader archive_;
    const ReadOptions& options_;
    Document document_;
    Part main_;
    const Part* current_ = nullptr;
    std::map<std::string, std::string> relationType_;
    std::string stylesPath_, numberingPath_, footnotesPath_, endnotesPath_, defaultStyle_, majorFont_, minorFont_;
    std::map<std::string, Style, std::less<>> styles_;
    RunFormat defaults_;
    ParagraphFormat paragraphDefaults_;
    Numbering numbering_;
    std::map<std::pair<int, int>, int> starts_;
    std::vector<Field> fields_;
    std::vector<std::vector<Block>> floating_;
    std::map<std::string, Notes> notes_;
    std::map<std::string, std::size_t> pictures_;
    std::uint64_t pictureBytes_ = 0;
    bool insideNote_ = false;
};

}

Result<Document> readDocx(const std::filesystem::path& path, const ReadOptions& options) {
    auto file = formats::InputFile::open(path);
    if (!file) return file.error();
    std::array<std::uint8_t, 8> head{};
    if ((*file)->size() >= head.size() && (*file)->readAt(0, head)) {
        constexpr std::array<std::uint8_t, 4> compound{0xD0, 0xCF, 0x11, 0xE0};
        if (std::ranges::equal(std::span(head).first(4), compound)) return Error{"error.documents.old_or_locked", {}};
    }
    auto archive = ZipReader::open(std::shared_ptr<formats::RandomAccess>(std::move(*file)));
    if (!archive) return archive.error();
    try {
        return Reader(std::move(*archive), options).read();
    } catch (const Failure& failure) {
        return failure.error;
    } catch (const std::bad_alloc&) {
        return Error{"error.documents.structure_limit", {}};
    }
}

}
