#include "html_read_style.h"

#include <array>
#include <map>

namespace mt::documents::docx_text_detail {
namespace {

constexpr std::array<std::string_view, 4> sides{"top", "right", "bottom", "left"};

std::optional<std::uint32_t> rgb(std::string_view value) {
    if (value.starts_with('#')) value.remove_prefix(1);
    if (value.size() != 3 && value.size() != 6) return {};
    std::uint32_t result = 0;
    const auto end = value.data() + value.size();
    const auto parsed = std::from_chars(value.data(), end, result, 16);
    if (parsed.ec != std::errc{} || parsed.ptr != end) return {};
    if (value.size() == 3) result = (((result & 0xf00) << 8) | ((result & 0x0f0) << 4) | (result & 0xf)) * 17;
    return result;
}

std::optional<std::uint32_t> cssColor(std::string_view value) {
    static const std::map<std::string_view, std::uint32_t> colors{
        {"black", 0}, {"white", 0xffffff}, {"red", 0xff0000}, {"green", 0x008000}, {"blue", 0x0000ff},
        {"yellow", 0xffff00}, {"gray", 0x808080}, {"grey", 0x808080}, {"silver", 0xc0c0c0}, {"maroon", 0x800000},
        {"purple", 0x800080}, {"fuchsia", 0xff00ff}, {"magenta", 0xff00ff}, {"lime", 0x00ff00}, {"olive", 0x808000},
        {"navy", 0x000080}, {"teal", 0x008080}, {"aqua", 0x00ffff}, {"cyan", 0x00ffff}, {"orange", 0xffa500},
        {"rebeccapurple", 0x663399}};
    const auto lower = asciiLower(value);
    if (const auto it = colors.find(lower); it != colors.end()) return it->second;
    if (lower.starts_with("rgb(") && lower.ends_with(')')) {
        std::string_view fields(lower.data() + 4, lower.size() - 5);
        std::uint32_t result = 0;
        for (int index = 0; index < 3; ++index) {
            const auto comma = fields.find(',');
            if ((comma == fields.npos) != (index == 2)) return {};
            auto field = trim(fields.substr(0, comma));
            const bool percent = field.ends_with('%');
            if (percent) field.remove_suffix(1);
            const auto amount = decimal<double>(field);
            if (!amount) return {};
            const auto component = std::clamp(*amount, 0.0, percent ? 100.0 : 255.0);
            result = (result << 8) | static_cast<std::uint32_t>(std::lround(percent ? component * 255 / 100 : component));
            if (comma != fields.npos) fields.remove_prefix(comma + 1);
        }
        return result;
    }
    return rgb(lower);
}

template<class Action>
void words(std::string_view text, Action action) {
    for (text = trim(text); !text.empty();) {
        const auto next = text.find_first_of(" \t\r\n\f");
        action(text.substr(0, next));
        if (next == text.npos) break;
        text = trim(text.substr(next + 1));
    }
}

Align align(std::string_view value) {
    if (value == "center" || value == "middle") return Align::Center;
    if (value == "right" || value == "end" || value == "bottom") return Align::End;
    if (value == "justify") return Align::Justify;
    return Align::Start;
}

void fontFamily(TextStyle& style, std::string_view value) {
    value = trim(value.substr(0, value.find(',')));
    if (value.size() > 1 && (value.front() == '\'' || value.front() == '"') && value.back() == value.front()) {
        value.remove_prefix(1);
        value.remove_suffix(1);
    }
    if (!value.empty() && value.size() <= 128) style.font = value;
}

void setSides(std::array<std::optional<double>, 4>& values, std::string_view name, std::string_view value, double font) {
    if (!name.empty()) {
        const auto side = std::ranges::find(sides, name);
        if (side != sides.end()) if (const auto length = htmlLength(value, font)) values[static_cast<std::size_t>(side - sides.begin())] = length;
        return;
    }
    std::array<std::optional<double>, 4> lengths;
    std::size_t count = 0;
    words(value, [&](std::string_view word) {
        if (count < lengths.size()) lengths[count] = htmlLength(word, font);
        ++count;
    });
    if (count == 0 || count > 4 || std::ranges::any_of(lengths.begin(), lengths.begin() + count, [](const auto& v) { return !v; })) return;
    values = {lengths[0], lengths[count > 1 ? 1 : 0], lengths[count > 2 ? 2 : 0], lengths[count > 3 ? 3 : count > 1 ? 1 : 0]};
}

void border(Edge& edge, std::string_view property, std::string_view value, double font) {
    if (property == "color") {
        if (const auto color = cssColor(value)) edge.color = *color;
    } else if (property == "width") {
        if (const auto width = htmlLength(value, font)) edge.widthPt = std::max(0.0, *width);
    } else if (property == "style") {
        if (value == "none" || value == "hidden") edge.widthPt = 0;
        else if (edge.widthPt == 0) edge.widthPt = 0.75;
    } else if (property.empty()) {
        edge = {0.75, 0, 0};
        if (const auto color = cssColor(value)) edge.color = *color;
        else words(value, [&](std::string_view word) {
            if (const auto width = htmlLength(word, font)) edge.widthPt = std::max(0.0, *width);
            else if (const auto color = cssColor(word)) edge.color = *color;
            else if (word == "none" || word == "hidden") edge.widthPt = 0;
        });
    }
}

void cssBorder(HtmlBox& box, std::string_view name, std::string_view value, double font) {
    const auto separator = name.find('-');
    const auto side = std::ranges::find(sides, name.substr(0, separator));
    if (side != sides.end()) {
        border(box.edges[static_cast<std::size_t>(side - sides.begin())], separator == name.npos ? "" : name.substr(separator + 1), value, font);
    } else {
        for (auto& edge : box.edges) border(edge, name, value, font);
    }
}

void css(HtmlStyle& style, HtmlBox& box, std::string_view key, std::string_view value) {
    auto& text = style.text;
    const double font = text.sizePt > 0 ? text.sizePt : 12;
    const auto length = [font](std::string_view input) { return htmlLength(input, font); };
    if (key == "font-family") { fontFamily(text, value); return; }
    const auto lower = asciiLower(value);
    value = lower;
    if (key == "font-weight") text.bold = oneOf(value, {"bold", "bolder"}) || decimal<int>(value).value_or(0) >= 600;
    else if (key == "font-style") text.italic = oneOf(value, {"italic", "oblique"});
    else if (key == "font-variant" || key == "font-variant-caps") text.smallCaps = value == "small-caps";
    else if (key == "font-size") {
        if (value.ends_with('%')) {
            if (const auto percent = decimal<double>(value.substr(0, value.size() - 1))) text.sizePt = std::clamp(font * *percent / 100, 1.0, 1638.0);
        } else if (const auto points = length(value); points && *points > 0) text.sizePt = std::clamp(*points, 1.0, 1638.0);
    } else if (key == "text-decoration" || key == "text-decoration-line") {
        text.underline = false;
        text.strike = false;
        words(value, [&](std::string_view word) {
            text.underline |= word == "underline";
            text.strike |= word == "line-through";
        });
    } else if (key == "text-align") style.align = align(value);
    else if (key == "vertical-align") {
        text.script = value == "super" ? Script::Superscript : value == "sub" ? Script::Subscript : Script::None;
        box.vertical = align(value);
    } else if (key == "color") {
        if (const auto color = cssColor(value)) text.color = color;
    } else if (key == "background" || key == "background-color") {
        if (const auto color = cssColor(value)) box.background = color;
        else if (value == "none" || value == "transparent") box.background.reset();
    } else if (key == "width") box.width = length(value);
    else if (key == "height") box.height = length(value);
    else if (key == "text-indent") box.indent = length(value).value_or(0);
    else if (key == "white-space") style.pre = oneOf(value, {"pre", "pre-wrap", "break-spaces"});
    else if (key == "line-height") {
        style.linePt = style.lineFactor = 0;
        if (const auto ratio = decimal<double>(value); ratio && *ratio > 0) style.lineFactor = *ratio;
        else if (value.ends_with('%')) style.lineFactor = decimal<double>(value.substr(0, value.size() - 1)).value_or(0) / 100;
        else style.linePt = std::max(0.0, length(value).value_or(0));
    } else if (key == "display") box.hidden |= value == "none";
    else if (key == "break-before" || key == "page-break-before") box.breakBefore = value == "page" || value == "always";
    else if (key == "margin" || key.starts_with("margin-")) setSides(box.margin, key.size() > 6 ? key.substr(7) : "", value, font);
    else if (key == "padding" || key.starts_with("padding-")) setSides(box.padding, key.size() > 7 ? key.substr(8) : "", value, font);
    else if (key == "border" || key.starts_with("border-")) cssBorder(box, key.size() > 6 ? key.substr(7) : "", value, font);
}

}

std::optional<double> htmlLength(std::string_view value, double font) {
    for (const auto& [unit, scale] : {std::pair<std::string_view, double>{"rem", 12}, {"em", font}, {"pt", 1}, {"px", 0.75},
        {"in", 72}, {"cm", 72 / 2.54}, {"mm", 72 / 25.4}, {"pc", 12}}) {
        if (!value.ends_with(unit)) continue;
        const auto number = decimal<double>(value.substr(0, value.size() - unit.size()));
        return number ? std::optional(std::clamp(*number * scale, -4000.0, 4000.0)) : std::nullopt;
    }
    const auto number = decimal<double>(value);
    return number ? std::optional(std::clamp(*number * 0.75, -4000.0, 4000.0)) : std::nullopt;
}

HtmlBox htmlStyle(const formats::HtmlNode& node, HtmlStyle& style) {
    HtmlBox box;
    const auto& name = node.name;
    auto& text = style.text;
    text.bold |= oneOf(name, {"b", "strong", "th"});
    text.italic |= oneOf(name, {"i", "em", "cite", "var", "dfn", "address"});
    text.underline |= name == "u" || name == "ins";
    text.strike |= oneOf(name, {"s", "strike", "del"});
    text.code |= oneOf(name, {"code", "kbd", "samp", "tt", "pre"});
    if (name == "sup") text.script = Script::Superscript;
    if (name == "sub") text.script = Script::Subscript;
    if (name == "mark") box.background = 0xffff00;
    if (name == "pre") style.pre = true;
    if (name == "small") text.sizePt = (text.sizePt > 0 ? text.sizePt : 12) * 0.8;
    if (const auto legacy = node.attribute("align")) style.align = align(asciiLower(*legacy));
    if (const auto legacy = node.attribute("valign")) box.vertical = align(asciiLower(*legacy));
    if (const auto legacy = node.attribute("bgcolor"); legacy && legacy->size() <= 64) box.background = cssColor(*legacy);
    if (const auto value = node.attribute("width")) box.width = htmlLength(trim(*value));
    if (const auto value = node.attribute("height")) box.height = htmlLength(trim(*value));
    if (name == "font") {
        if (const auto legacy = node.attribute("face")) fontFamily(text, *legacy);
        if (const auto legacy = node.attribute("color"); legacy && legacy->size() <= 64) text.color = cssColor(*legacy);
    }
    box.hidden = node.attribute("hidden").has_value();
    auto declarations = node.attribute("style").value_or("");
    if (declarations.size() > 4096) return box;
    while (!declarations.empty()) {
        const auto end = declarations.find(';');
        const auto entry = declarations.substr(0, end);
        const auto colon = entry.find(':');
        if (colon != entry.npos) {
            auto value = trim(entry.substr(colon + 1));
            if (value.ends_with("!important")) value = trim(value.substr(0, value.size() - 10));
            css(style, box, asciiLower(trim(entry.substr(0, colon))), value);
        }
        if (end == declarations.npos) break;
        declarations.remove_prefix(end + 1);
    }
    return box;
}

}
