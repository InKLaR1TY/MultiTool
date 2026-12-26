#include "math.h"

namespace mt::documents {
namespace {

using formats::escapeXml;
using formats::XmlNode;

std::string property(const XmlNode& node, std::string_view holder, std::string_view name, std::string_view fallback) {
    const auto* found = node.child(holder);
    found = found ? found->child(name) : nullptr;
    const auto value = found ? found->attribute("val") : std::nullopt;
    return std::string(value ? *value : found ? std::string_view{} : fallback);
}

bool enabled(const XmlNode& node, std::string_view holder, std::string_view name) {
    const auto* found = node.child(holder);
    found = found ? found->child(name) : nullptr;
    if (!found) return false;
    const auto value = found->attribute("val").value_or("1");
    return value != "0" && value != "off" && value != "false";
}

Formula operator+(Formula left, const Formula& right) {
    left.mathml += right.mathml;
    left.text += right.text;
    return left;
}

Formula wrap(std::string_view tag, Formula inner, std::string_view attributes = {}) {
    inner.mathml = "<" + std::string(tag) + std::string(attributes) + ">" + inner.mathml + "</" + std::string(tag) + ">";
    return inner;
}

Formula symbol(std::string_view text) {
    return {"<mo>" + escapeXml(text) + "</mo>", std::string(text)};
}

std::string typedSign(std::string_view letter, std::string_view before) {
    const bool sign = letter == "-" || letter == "+" || letter == "\xC2\xB1";
    const bool prefix = sign && before.ends_with("</mo>") && !before.ends_with(")</mo>") && !before.ends_with("]</mo>") && !before.ends_with("}</mo>");
    const bool bracket = letter.size() == 1 && std::string_view("()[]{}|/").find(letter[0]) != std::string_view::npos;
    return "<mo" + std::string(prefix ? " form=\"prefix\"" : bracket ? " stretchy=\"false\"" : "") + ">" +
        escapeXml(letter == "-" ? std::string_view("\xE2\x88\x92") : letter) + "</mo>";
}

std::string grouped(const std::string& text) {
    std::size_t characters = 0;
    for (const auto byte : text) characters += (static_cast<unsigned char>(byte) & 0xC0) != 0x80;
    return characters > 1 ? "(" + text + ")" : text;
}

bool numeric(std::string_view text) {
    return !text.empty() && text.find_first_not_of("0123456789., ") == std::string_view::npos;
}

Formula run(const XmlNode& node) {
    Formula result;
    const bool plain = node.child("rPr") && (node.child("rPr")->child("nor") || property(node, "rPr", "sty", "") == "p");
    for (const auto& child : node.children) {
        if (child.localName() != "t") continue;
        const auto text = child.textContent();
        result.text += text;
        std::string part;
        const auto flush = [&] {
            if (part.empty()) return;
            if (numeric(part)) result.mathml += "<mn>" + escapeXml(part) + "</mn>";
            else if (plain) result.mathml += "<mtext>" + escapeXml(part) + "</mtext>";
            else result.mathml += "<mi>" + escapeXml(part) + "</mi>";
            part.clear();
        };
        for (std::size_t at = 0; at < text.size();) {
            std::size_t length = 1;
            while (at + length < text.size() && (static_cast<unsigned char>(text[at + length]) & 0xC0) == 0x80) ++length;
            const auto letter = std::string_view(text).substr(at, length);
            at += length;
            const bool mathematical = letter.size() == 3 && (letter.starts_with("\xE2\x88") || letter.starts_with("\xE2\x89") || letter.starts_with("\xE2\x86"));
            const bool operation = mathematical || (letter.size() == 1 && std::string_view("+-=<>*/|()[]{},;:!").find(letter[0]) != std::string_view::npos) ||
                letter == "\xC2\xB1" || letter == "\xC3\x97" || letter == "\xC3\xB7" || letter == "\xC2\xB7";
            const bool digit = letter.size() == 1 && letter[0] >= '0' && letter[0] <= '9';
            const bool decimal = letter == "," || letter == ".";
            if (plain && !operation) part += letter;
            else if (digit || (decimal && numeric(part) && at < text.size() && text[at] >= '0' && text[at] <= '9')) {
                if (!numeric(part)) flush();
                part += letter;
            } else if (operation) {
                flush();
                result.mathml += typedSign(letter, result.mathml);
            } else {
                flush();
                if (letter != " ") part = letter;
                flush();
            }
        }
        flush();
    }
    return result;
}

Formula convert(const XmlNode& node);

Formula children(const XmlNode& node) {
    Formula result;
    for (const auto& child : node.children) {
        if (child.kind == XmlNode::Kind::Element) result = std::move(result) + convert(child);
    }
    return result;
}

Formula part(const XmlNode& node, std::string_view name) {
    const auto* found = node.child(name);
    return wrap("mrow", found ? children(*found) : Formula{});
}

Formula script(const XmlNode& node, std::string_view name) {
    auto inner = part(node, name);
    std::string tight;
    std::size_t from = 0;
    for (auto at = inner.mathml.find("<mo"); at != std::string::npos; at = inner.mathml.find("<mo", from)) {
        const auto end = at + 3;
        tight.append(inner.mathml, from, end - from);
        if (end < inner.mathml.size() && (inner.mathml[end] == '>' || inner.mathml[end] == ' ') && inner.mathml.compare(end, 7, " lspace") != 0) tight += " lspace=\"0\" rspace=\"0\"";
        from = end;
    }
    inner.mathml = tight + inner.mathml.substr(from);
    return inner;
}

Formula delimited(const XmlNode& node) {
    const auto open = property(node, "dPr", "begChr", "("), close = property(node, "dPr", "endChr", ")");
    const auto separator = property(node, "dPr", "sepChr", "|");
    Formula result = open.empty() ? Formula{} : symbol(open);
    bool first = true;
    for (const auto& child : node.children) {
        if (child.localName() != "e") continue;
        if (!first) result = std::move(result) + symbol(separator);
        first = false;
        result = std::move(result) + wrap("mrow", children(child));
    }
    if (!close.empty()) result = std::move(result) + symbol(close);
    return wrap("mrow", std::move(result));
}

Formula grid(const XmlNode& node, bool matrix) {
    Formula result;
    const auto cell = [](const XmlNode& content) { return wrap("mtd", children(content)); };
    for (const auto& child : node.children) {
        if (matrix && child.localName() == "mr") {
            Formula row;
            for (const auto& item : child.children) {
                if (item.localName() != "e") continue;
                if (!row.text.empty()) row.text += ", ";
                row = std::move(row) + cell(item);
            }
            if (!result.text.empty()) result.text += "; ";
            result = std::move(result) + wrap("mtr", std::move(row));
        } else if (!matrix && child.localName() == "e") {
            if (!result.text.empty()) result.text += "; ";
            result = std::move(result) + wrap("mtr", cell(child));
        }
    }
    return wrap("mtable", std::move(result));
}

Formula large(const XmlNode& node) {
    auto sign = property(node, "naryPr", "chr", "\xE2\x88\xAB");
    const auto low = script(node, "sub"), high = script(node, "sup");
    const bool hasLow = !low.text.empty(), hasHigh = !high.text.empty();
    const bool under = property(node, "naryPr", "limLoc", sign == "\xE2\x88\xAB" ? "subSup" : "undOvr") == "undOvr";
    Formula head = symbol(sign);
    if (hasLow && hasHigh) head = wrap(under ? "munderover" : "msubsup", {head.mathml + low.mathml + high.mathml, {}});
    else if (hasLow) head = wrap(under ? "munder" : "msub", {head.mathml + low.mathml, {}});
    else if (hasHigh) head = wrap(under ? "mover" : "msup", {head.mathml + high.mathml, {}});
    head.text = sign + (hasLow ? "_" + grouped(low.text) : "") + (hasHigh ? "^" + grouped(high.text) : "") + " ";
    return std::move(head) + part(node, "e");
}

Formula convert(const XmlNode& node) {
    const auto name = node.localName();
    if (name.ends_with("Pr")) return {};
    if (name == "r") return run(node);
    if (name == "d") return delimited(node);
    if (name == "m") return grid(node, true);
    if (name == "eqArr") return grid(node, false);
    if (name == "nary") return large(node);
    if (name == "f") {
        const auto top = part(node, "num"), bottom = part(node, "den");
        const auto type = property(node, "fPr", "type", "bar");
        return {"<mfrac" + std::string(type == "noBar" ? " linethickness=\"0\"" : "") + ">" + top.mathml + bottom.mathml + "</mfrac>",
            grouped(top.text) + "/" + grouped(bottom.text)};
    }
    if (name == "sSup" || name == "sSub" || name == "sSubSup") {
        const auto base = part(node, "e"), low = script(node, "sub"), high = script(node, "sup");
        const bool hasLow = name != "sSup", hasHigh = name != "sSub";
        const std::string_view tag = hasLow && hasHigh ? "msubsup" : hasLow ? "msub" : "msup";
        return wrap(tag, {base.mathml + (hasLow ? low.mathml : "") + (hasHigh ? high.mathml : ""),
            base.text + (hasLow ? "_" + grouped(low.text) : "") + (hasHigh ? "^" + grouped(high.text) : "")});
    }
    if (name == "sPre") {
        const auto base = part(node, "e"), low = script(node, "sub"), high = script(node, "sup");
        return {"<mmultiscripts>" + base.mathml + "<mprescripts/>" + low.mathml + high.mathml + "</mmultiscripts>",
            "_" + grouped(low.text) + "^" + grouped(high.text) + base.text};
    }
    if (name == "rad") {
        const auto base = part(node, "e"), degree = part(node, "deg");
        if (enabled(node, "radPr", "degHide") || degree.text.empty()) return {"<msqrt>" + base.mathml + "</msqrt>", "\xE2\x88\x9A" + grouped(base.text)};
        return {"<mroot>" + base.mathml + degree.mathml + "</mroot>", grouped(degree.text) + "\xE2\x88\x9A" + grouped(base.text)};
    }
    if (name == "func") return part(node, "fName") + symbol("\xE2\x81\xA1") + part(node, "e");
    if (name == "limLow" || name == "limUpp") {
        const auto base = part(node, "e"), limit = part(node, "lim");
        return {(name == "limLow" ? "<munder>" : "<mover>") + base.mathml + limit.mathml + (name == "limLow" ? "</munder>" : "</mover>"),
            base.text + (name == "limLow" ? "_" : "^") + grouped(limit.text) + " "};
    }
    if (name == "acc" || name == "bar" || name == "groupChr") {
        const auto base = part(node, "e");
        const auto holder = std::string(name) + "Pr";
        const bool top = name == "acc" || property(node, holder, "pos", name == "bar" ? "bot" : "bot") == "top";
        const auto mark = name == "bar" ? std::string("\xC2\xAF") : property(node, holder, "chr", name == "acc" ? "\xCC\x82" : "\xE2\x8F\x9F");
        return {(top ? "<mover accent=\"true\">" : "<munder>") + base.mathml + symbol(mark).mathml + (top ? "</mover>" : "</munder>"), base.text};
    }
    return children(node);
}

}

Formula readOfficeMath(const XmlNode& node, bool display) {
    auto result = convert(node);
    result.mathml = "<math xmlns=\"http://www.w3.org/1998/Math/MathML\"" + std::string(display ? " displaystyle=\"true\"" : "") + "><mrow>" + result.mathml + "</mrow></math>";
    return result;
}

}
