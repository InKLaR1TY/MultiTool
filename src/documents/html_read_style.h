#pragma once

#include "docx_text_detail.h"
#include "formats/html.h"

namespace mt::documents::docx_text_detail {

struct HtmlStyle {
    TextStyle text;
    Align align = Align::Start;
    bool pre = false;
    double lineFactor = 0, linePt = 0;
};

struct HtmlBox {
    std::array<std::optional<double>, 4> margin, padding;
    std::array<Edge, 4> edges{};
    std::optional<double> width, height;
    std::optional<std::uint32_t> background;
    double indent = 0;
    Align vertical = Align::Start;
    bool hidden = false, breakBefore = false;
};

std::optional<double> htmlLength(std::string_view value, double font = 12);
HtmlBox htmlStyle(const formats::HtmlNode& node, HtmlStyle& style);

}
