#include "html_detail.h"

#include "detail.h"

#include <algorithm>
#include <array>

namespace mt::formats {

namespace {

using detail::oneOf;

enum class UrlKind { Empty, Fragment, Relative, External, Data, Link, Forbidden };

std::string cleanUrl(std::string_view url) {
    std::string result;
    for (const char letter : url) {
        if (static_cast<unsigned char>(letter) > 0x20) result += letter;
    }
    return result;
}

UrlKind classifyUrl(std::string_view source) {
    std::string url = cleanUrl(source);
    if (url.empty()) return UrlKind::Empty;
    if (url[0] == '#') return UrlKind::Fragment;
    std::replace(url.begin(), url.end(), '\\', '/');
    if (url.starts_with("//")) return UrlKind::External;
    const std::size_t mark = url.find_first_of(":/?#");
    if (mark == url.npos || url[mark] != ':') return UrlKind::Relative;
    std::string scheme;
    for (const char letter : url.substr(0, mark)) scheme += detail::lower(letter);
    if (scheme == "http" || scheme == "https") return UrlKind::External;
    if (scheme == "mailto" || scheme == "tel" || scheme == "ftp") return UrlKind::Link;
    return scheme == "data" ? UrlKind::Data : UrlKind::Forbidden;
}

bool isMediaData(std::string_view source) {
    const std::string url = cleanUrl(source);
    for (const std::string_view type : {"data:image/", "data:font/", "data:application/font", "data:application/x-font", "data:application/vnd.ms-fontobject"}) {
        if (detail::startsWithNoCase(url, type)) return true;
    }
    return false;
}

class Sanitizer {
public:
    explicit Sanitizer(const HtmlSanitizeOptions& options) : options_(options) {}

    SanitizedHtml run(const HtmlNode& source) {
        std::vector<HtmlNode> nodes;
        clean(source, nodes, false);
        if (source.kind == HtmlNode::Kind::Document) {
            result_.document = std::move(nodes.front());
        } else {
            result_.document = {HtmlNode::Kind::Document, {}, {}, {}, std::move(nodes)};
        }
        return std::move(result_);
    }

private:
    bool resourceAllowed(std::string_view url) {
        bool allowed = false;
        switch (classifyUrl(url)) {
        case UrlKind::Empty:
        case UrlKind::Fragment: allowed = true; break;
        case UrlKind::Relative: allowed = options_.relativeResources; break;
        case UrlKind::External: allowed = options_.externalResources; break;
        case UrlKind::Data: allowed = isMediaData(url); break;
        case UrlKind::Link:
        case UrlKind::Forbidden: break;
        }
        result_.blockedResources += !allowed;
        return allowed;
    }

    static std::string readEscape(std::string_view css, std::size_t& position) {
        std::string result;
        ++position;
        if (position >= css.size()) return result;
        const auto digitOf = [](char letter) {
            const char small = detail::lower(letter);
            return detail::isDigit(small) ? small - '0' : small >= 'a' && small <= 'f' ? small - 'a' + 10 : -1;
        };
        if (digitOf(css[position]) < 0) {
            if (css[position] != '\n') result += css[position];
            ++position;
            return result;
        }
        std::uint32_t code = 0;
        for (int count = 0; count < 6 && position < css.size() && digitOf(css[position]) >= 0; ++count, ++position) {
            code = code * 16 + static_cast<std::uint32_t>(digitOf(css[position]));
        }
        if (position < css.size() && detail::isSpace(css[position])) ++position;
        const bool valid = code && code <= 0x10FFFF && (code < 0xD800 || code > 0xDFFF);
        detail::appendUtf8(result, valid ? code : 0xFFFD);
        return result;
    }

    static std::string readString(std::string_view css, std::size_t& position) {
        const char quote = css[position++];
        std::string result;
        while (position < css.size() && css[position] != quote && css[position] != '\n') {
            if (css[position] == '\\') result += readEscape(css, position);
            else result += css[position++];
        }
        if (position < css.size()) ++position;
        return result;
    }

    static bool isNameLetter(char letter) {
        return detail::isAlnum(letter) || letter == '-' || letter == '_' || static_cast<unsigned char>(letter) >= 0x80;
    }

    static std::string escaped(char letter) {
        constexpr std::string_view digits = "0123456789abcdef";
        const auto value = static_cast<unsigned char>(letter);
        return {'\\', digits[value >> 4], digits[value & 15], ' '};
    }

    static std::string quoted(std::string_view text) {
        std::string result = "\"";
        for (const char letter : text) {
            if (letter == '"' || letter == '\\' || letter == '<' || letter == '>' || letter == '&' || static_cast<unsigned char>(letter) < 0x20) result += escaped(letter);
            else result += letter;
        }
        return result + '"';
    }

    static void skipBlock(std::string_view css, std::size_t& position) {
        int depth = 1;
        while (position < css.size() && depth) {
            const char letter = css[position];
            if (letter == '"' || letter == '\'') {
                readString(css, position);
                continue;
            }
            if (letter == '\\') {
                readEscape(css, position);
                continue;
            }
            ++position;
            depth += letter == '(' ? 1 : letter == ')' ? -1 : 0;
        }
    }

    std::string readUrl(std::string_view css, std::size_t& position) {
        while (position < css.size() && detail::isSpace(css[position])) ++position;
        std::string url;
        if (position < css.size() && (css[position] == '"' || css[position] == '\'')) {
            url = readString(css, position);
            skipBlock(css, position);
        } else {
            while (position < css.size() && css[position] != ')') {
                if (css[position] == '\\') url += readEscape(css, position);
                else url += css[position++];
            }
            if (position < css.size()) ++position;
            while (!url.empty() && detail::isSpace(url.back())) url.pop_back();
        }
        return resourceAllowed(url) ? "url(" + quoted(url) + ")" : "none";
    }

    std::string cleanCss(std::string_view css) {
        std::string output;
        for (std::size_t position = 0; position < css.size();) {
            const char letter = css[position];
            if (css.substr(position, 2) == "/*") {
                const std::size_t end = css.find("*/", position + 2);
                position = end == css.npos ? css.size() : end + 2;
                output += ' ';
            } else if (letter == '"' || letter == '\'') {
                output += quoted(readString(css, position));
            } else if (isNameLetter(letter) || letter == '\\') {
                std::string plain;
                std::string safe;
                while (position < css.size() && (isNameLetter(css[position]) || css[position] == '\\')) {
                    const std::string part = css[position] == '\\' ? readEscape(css, position) : std::string(1, css[position++]);
                    plain += part;
                    for (const char symbol : part) safe += isNameLetter(symbol) ? std::string(1, symbol) : escaped(symbol);
                }
                for (char& symbol : plain) symbol = detail::lower(symbol);
                const bool function = position < css.size() && css[position] == '(';
                if (function && plain == "url") {
                    output += readUrl(css, ++position);
                } else if (function && oneOf(plain, {"expression", "image-set", "-webkit-image-set", "image", "src", "url-prefix", "domain"})) {
                    skipBlock(css, ++position);
                    output += "none";
                    ++result_.blockedResources;
                } else if (output.ends_with('@') && oneOf(plain, {"import", "charset", "namespace", "document", "-moz-document"})) {
                    output.pop_back();
                    while (position < css.size() && css[position] != ';' && css[position] != '{') {
                        if (css[position] == '"' || css[position] == '\'') readString(css, position);
                        else if (css[position] == '(') skipBlock(css, ++position);
                        else if (css[position] == '\\') readEscape(css, position);
                        else ++position;
                    }
                    if (position < css.size() && css[position] == ';') ++position;
                    ++result_.blockedResources;
                } else {
                    output += safe;
                }
            } else {
                const bool comparison = letter == '<' && position + 1 < css.size() && (css[position + 1] == ' ' || css[position + 1] == '=');
                if (letter == '\n' || letter == '\t' || (static_cast<unsigned char>(letter) >= 0x20 && (letter != '<' || comparison))) output += letter;
                ++position;
            }
        }
        return output;
    }

    static bool isGlobalAttribute(std::string_view name) {
        return oneOf(name, {"abbr", "align", "alt", "bgcolor", "border", "cellpadding", "cellspacing", "char", "charoff", "class", "clear",
            "color", "cols", "colspan", "compact", "coords", "datetime", "dir", "epub:type", "face", "frame", "headers", "height", "hidden",
            "hspace", "id", "lang", "name", "noshade", "nowrap", "open", "reversed", "role", "rows", "rowspan", "rules", "scope", "shape",
            "size", "span", "start", "summary", "title", "type", "usemap", "valign", "value", "vspace", "width", "xml:lang"});
    }

    static bool isSvgElement(std::string_view name) {
        return oneOf(name, {"svg", "g", "path", "rect", "circle", "ellipse", "line", "polyline", "polygon", "text", "tspan", "textpath",
            "defs", "lineargradient", "radialgradient", "stop", "clippath", "mask", "pattern", "symbol", "use", "marker", "image"});
    }

    static bool isSvgAttribute(std::string_view name) {
        return oneOf(name, {"class", "clippathunits", "cx", "cy", "d", "dx", "dy", "fx", "fy", "gradienttransform", "gradientunits", "height",
            "id", "marker-end", "marker-mid", "marker-start", "markerheight", "markerunits", "markerwidth", "mask", "maskcontentunits", "maskunits",
            "offset", "opacity", "orient", "pathlength", "patterncontentunits", "patterntransform", "patternunits", "points", "preserveaspectratio",
            "r", "refx", "refy", "rotate", "rx", "ry", "spreadmethod", "startoffset", "text-anchor", "textlength", "transform", "version",
            "viewbox", "width", "x", "x1", "x2", "xmlns", "xmlns:xlink", "y", "y1", "y2", "clip-path", "clip-rule", "color", "display",
            "dominant-baseline", "fill", "fill-opacity", "fill-rule", "filter", "font-family", "font-size", "font-style", "font-weight",
            "letter-spacing", "stop-color", "stop-opacity", "stroke", "stroke-dasharray", "stroke-dashoffset", "stroke-linecap",
            "stroke-linejoin", "stroke-miterlimit", "stroke-opacity", "stroke-width", "visibility"});
    }

    static bool isHtmlElement(std::string_view name) {
        return detail::isHeading(name) || (detail::isBlockElement(name) && !oneOf(name, {"form", "fieldset", "legend", "plaintext", "xmp"}))
            || oneOf(name, {"a", "abbr", "acronym", "area", "b", "bdi", "bdo", "big", "br", "cite", "code", "col", "colgroup", "data", "del",
                "dfn", "em", "font", "i", "img", "ins", "kbd", "map", "mark", "nobr", "q", "rp", "rt", "ruby", "s", "samp", "small", "span",
                "strike", "strong", "sub", "sup", "time", "tt", "u", "var", "wbr", "head"});
    }

    static bool dropsContent(std::string_view name) {
        return oneOf(name, {"applet", "audio", "base", "canvas", "embed", "frame", "frameset", "iframe", "link", "math", "meta", "noembed",
            "noframes", "object", "param", "script", "select", "datalist", "source", "template", "textarea", "track", "video", "foreignobject",
            "animate", "animatemotion", "animatetransform", "set", "handler", "listener"});
    }

    void cleanAttributes(const HtmlNode& source, HtmlNode& target, bool svg) {
        for (const auto& [name, value] : source.attributes) {
            const bool link = name == "href" || name == "xlink:href";
            if (name == "style") {
                if (options_.styles) target.attributes.push_back({name, cleanCss(value)});
            } else if (link && source.name == "a") {
                const UrlKind kind = classifyUrl(value);
                if (kind != UrlKind::Forbidden && kind != UrlKind::Data) target.attributes.push_back({"href", value});
                else ++result_.removedAttributes;
            } else if (link && source.name == "area") {
                if (detail::isSafeLink(value)) target.attributes.push_back({"href", value});
            } else if ((name == "src" && source.name == "img") || (svg && link && source.name == "image")) {
                if (resourceAllowed(value)) target.attributes.push_back({name, value});
            } else if (svg && link) {
                if (classifyUrl(value) == UrlKind::Fragment) target.attributes.push_back({name, value});
                else ++result_.removedAttributes;
            } else if (name == "background" && options_.styles) {
                if (resourceAllowed(value)) target.attributes.push_back({name, value});
            } else if (svg ? isSvgAttribute(name) : isGlobalAttribute(name)) {
                const bool styled = svg && value.find_first_of("(\\") != value.npos && !oneOf(name, {"transform", "gradienttransform", "patterntransform"});
                target.attributes.push_back({name, styled ? cleanCss(value) : value});
            } else {
                ++result_.removedAttributes;
            }
        }
    }

    void clean(const HtmlNode& source, std::vector<HtmlNode>& output, bool svg) {
        if (source.kind == HtmlNode::Kind::Comment) return;
        if (source.kind == HtmlNode::Kind::Text || source.kind == HtmlNode::Kind::Doctype) {
            output.push_back({source.kind, {}, source.text, {}, {}});
            return;
        }
        if (source.kind == HtmlNode::Kind::Document) {
            HtmlNode document{HtmlNode::Kind::Document, {}, {}, {}, {}};
            for (const HtmlNode& child : source.children) clean(child, document.children, false);
            output.push_back(std::move(document));
            return;
        }
        if (source.is("style") && options_.styles && !svg) {
            HtmlNode style{HtmlNode::Kind::Element, "style", {}, {}, {}};
            if (const auto media = source.attribute("media")) style.attributes.push_back({"media", std::string(*media)});
            style.children.push_back({HtmlNode::Kind::Text, {}, cleanCss(source.textContent()), {}, {}});
            output.push_back(std::move(style));
            return;
        }
        const auto type = source.attribute("type");
        if (source.is("input") && type && *type == "checkbox") {
            HtmlNode box{HtmlNode::Kind::Element, "input", {}, {{"type", "checkbox"}}, {}};
            if (source.attribute("checked")) box.attributes.push_back({"checked", ""});
            box.attributes.push_back({"disabled", ""});
            output.push_back(std::move(box));
            return;
        }
        if (source.is("title") && !svg) {
            output.push_back({HtmlNode::Kind::Element, "title", {}, {}, {{HtmlNode::Kind::Text, {}, source.textContent(), {}, {}}}});
            return;
        }
        if (dropsContent(source.name) || source.is("style") || source.is("title") || source.is("input")) {
            ++result_.removedElements;
            return;
        }
        const bool inSvg = svg || source.is("svg");
        const bool allowed = inSvg ? isSvgElement(source.name) || source.is("a") : isHtmlElement(source.name);
        if (!allowed) {
            ++result_.removedElements;
            if (inSvg) return;
            for (const HtmlNode& child : source.children) clean(child, output, false);
            return;
        }
        HtmlNode target{HtmlNode::Kind::Element, source.name, {}, {}, {}};
        cleanAttributes(source, target, inSvg);
        if (source.is("head")) target.children.push_back({HtmlNode::Kind::Element, "meta", {}, {{"charset", "utf-8"}}, {}});
        for (const HtmlNode& child : source.children) clean(child, target.children, inSvg);
        output.push_back(std::move(target));
    }

    const HtmlSanitizeOptions& options_;
    SanitizedHtml result_;
};

}

namespace detail {

bool isSafeLink(std::string_view url) {
    const UrlKind kind = classifyUrl(url);
    return kind != UrlKind::Forbidden && kind != UrlKind::Data;
}

bool isExternalUrl(std::string_view url) {
    return classifyUrl(url) == UrlKind::External;
}

}

Result<SanitizedHtml> sanitizeHtml(const HtmlNode& document, const HtmlSanitizeOptions& options) {
    return detail::guarded([&] { return Sanitizer(options).run(document); });
}

}
