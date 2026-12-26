#include "docx_write_detail.h"

namespace mt::documents::docx_text_detail {
namespace {

using formats::XmlNode;
using formats::XmlWriter;
using Nodes = std::vector<const XmlNode*>;

Nodes elements(const XmlNode& node, bool& nonblank) {
    Nodes result;
    for (const auto& child : node.children) {
        if (child.kind == XmlNode::Kind::Element) result.push_back(&child);
        if (child.kind == XmlNode::Kind::Text && !trim(child.text).empty()) nonblank = true;
    }
    return result;
}

bool token(std::string_view name) { return oneOf(name, {"mi", "mn", "mo", "mtext", "ms"}); }

bool simple(const XmlNode& node, std::stop_token stop) {
    checkStop(stop);
    if (!node.uri.empty() && node.uri != "http://www.w3.org/1998/Math/MathML") return false;
    const auto name = node.localName();
    bool nonblank = false;
    const auto children = elements(node, nonblank);
    if (token(name)) return children.empty();
    if (nonblank) return false;
    if (oneOf(name, {"mfrac", "mroot", "msub", "msup", "munder", "mover"})) {
        if (children.size() != 2) return false;
    } else if (oneOf(name, {"msubsup", "munderover"})) {
        if (children.size() != 3) return false;
    } else if (!oneOf(name, {"math", "mrow", "msqrt", "mstyle"})) return false;
    return std::ranges::all_of(children, [&](const auto* child) { return simple(*child, stop); });
}

void mathNode(XmlWriter& xml, const XmlNode& node, const TextStyle& style, std::stop_token stop);

void argument(XmlWriter& xml, std::string_view name, const XmlNode& node, const TextStyle& style, std::stop_token stop) {
    xml.start(name);
    mathNode(xml, node, style, stop);
    xml.end();
}

void mathRun(XmlWriter& xml, const XmlNode& node, const TextStyle& style) {
    xml.start("m:r");
    const auto variant = node.attribute("mathvariant").value_or("");
    const auto name = node.localName();
    if (variant == "normal" || name == "mtext" || name == "ms") {
        xml.start("m:rPr").start("m:sty").attribute("m:val", "p").end().end();
    } else if (variant == "bold" || variant == "bold-italic") {
        xml.start("m:rPr").start("m:sty").attribute("m:val", variant == "bold" ? "b" : "bi").end().end();
    }
    if (std::isfinite(style.sizePt) && style.sizePt > 0) {
        xml.start("w:rPr").start("w:sz").attribute("w:val", std::to_string(std::lround(std::clamp(style.sizePt, 1.0, 1638.0) * 2))).end().end();
    }
    xml.start("m:t").attribute("xml:space", "preserve").text(node.textContent()).end().end();
}

void mathNode(XmlWriter& xml, const XmlNode& node, const TextStyle& style, std::stop_token stop) {
    checkStop(stop);
    const auto name = node.localName();
    if (token(name)) {
        mathRun(xml, node, style);
        return;
    }
    bool nonblank = false;
    const auto children = elements(node, nonblank);
    const auto arg = [&](std::string_view tag, std::size_t at) { argument(xml, tag, *children[at], style, stop); };
    if (name == "mfrac") {
        xml.start("m:f");
        const auto thickness = node.attribute("linethickness").value_or("");
        if (thickness == "0" || thickness == "0px" || thickness == "0pt") {
            xml.start("m:fPr").start("m:type").attribute("m:val", "noBar").end().end();
        }
        arg("m:num", 0);
        arg("m:den", 1);
        xml.end();
    } else if (name == "msqrt" || name == "mroot") {
        xml.start("m:rad");
        if (name == "msqrt") {
            xml.start("m:radPr").start("m:degHide").attribute("m:val", "1").end().end();
            xml.start("m:deg").end().start("m:e");
            for (const auto* child : children) mathNode(xml, *child, style, stop);
            xml.end();
        } else {
            arg("m:deg", 1);
            arg("m:e", 0);
        }
        xml.end();
    } else if (oneOf(name, {"msub", "msup", "msubsup"})) {
        xml.start(name == "msub" ? "m:sSub" : name == "msup" ? "m:sSup" : "m:sSubSup");
        arg("m:e", 0);
        if (name != "msup") arg("m:sub", 1);
        if (name != "msub") arg("m:sup", name == "msup" ? 1 : 2);
        xml.end();
    } else if (oneOf(name, {"munder", "mover", "munderover"})) {
        if (name == "munderover") xml.start("m:limUpp").start("m:e");
        xml.start(name == "mover" ? "m:limUpp" : "m:limLow");
        arg("m:e", 0);
        arg("m:lim", 1);
        xml.end();
        if (name == "munderover") {
            xml.end();
            arg("m:lim", 2);
            xml.end();
        }
    } else {
        for (const auto* child : children) mathNode(xml, *child, style, stop);
    }
}

}

bool writeMath(XmlWriter& xml, const Inline& formula, std::stop_token stop) {
    if (formula.mathml.empty() || formula.mathml.size() > 65536) return false;
    formats::XmlTreeOptions options;
    options.reader.maxDepth = 32;
    options.reader.stop = stop;
    options.maxBytes = 65536;
    options.maxNodes = 2048;
    const auto node = formats::parseXml(formats::asBytes(formula.mathml), options);
    checkStop(stop);
    if (!node || node->localName() != "math" || !simple(*node, stop)) return false;
    xml.start("m:oMath");
    mathNode(xml, *node, formula.style, stop);
    xml.end();
    return true;
}

}
