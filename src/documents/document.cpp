#include "document.h"

#include <algorithm>

namespace mt::documents {

void Document::notice(std::string key, std::string detail) {
    Notice added{std::move(key), std::move(detail)};
    if (std::ranges::find(notices, added) == notices.end()) notices.push_back(std::move(added));
}

std::size_t Document::addPicture(Picture picture) {
    for (std::size_t at = 0; at < pictures.size(); ++at) {
        if (pictures[at].bytes == picture.bytes) return at;
    }
    pictures.push_back(std::move(picture));
    return pictures.size() - 1;
}

bool safeMathElement(std::string_view name) {
    constexpr std::string_view known[]{"math", "mrow", "mi", "mn", "mo", "ms", "mtext", "mspace", "mfrac", "msqrt", "mroot", "mstyle", "merror",
        "mpadded", "mphantom", "mfenced", "menclose", "msub", "msup", "msubsup", "munder", "mover", "munderover", "mmultiscripts",
        "mprescripts", "none", "mtable", "mtr", "mlabeledtr", "mtd", "semantics"};
    return std::ranges::find(known, name) != std::end(known);
}

bool safeMathAttribute(std::string_view name) {
    constexpr std::string_view known[]{"display", "displaystyle", "scriptlevel", "mathvariant", "mathsize", "mathcolor", "mathbackground", "dir",
        "form", "fence", "separator", "separators", "stretchy", "symmetric", "largeop", "movablelimits", "accent", "accentunder", "lspace", "rspace",
        "minsize", "maxsize", "linethickness", "bevelled", "numalign", "denomalign", "width", "height", "depth", "voffset", "open", "close",
        "notation", "columnalign", "rowalign", "columnspacing", "rowspacing", "columnspan", "rowspan", "columnlines", "rowlines", "frame",
        "framespacing", "align"};
    return std::ranges::find(known, name) != std::end(known);
}

namespace {

void dressBlocks(std::vector<Block>& blocks, double body, bool cells) {
    constexpr double sizes[]{20, 16, 13.5, 12, 11, 11};
    for (std::size_t at = 0; at < blocks.size(); ++at) {
        auto& block = blocks[at];
        const bool plain = block.beforePt == 0 && block.afterPt == 0;
        if (block.kind == Block::Kind::Heading) {
            const auto size = std::max(body, sizes[std::clamp(block.level, 1, 6) - 1]);
            for (auto& part : block.content) {
                if (part.style.sizePt == 0) part.style.sizePt = size;
                if (plain) part.style.bold = true;
            }
            if (plain && at) block.beforePt = size * 0.8;
            if (plain) block.afterPt = 6;
            block.keepWithNext = true;
        } else if (block.item) {
            if (block.leftPt == 0) block.leftPt = 20.0 * (block.item->level + 1);
            if (block.firstPt == 0) block.firstPt = -20;
            const bool last = at + 1 == blocks.size() || !blocks[at + 1].item;
            if (plain) block.afterPt = last && !cells ? 8 : 2;
        } else if (block.kind == Block::Kind::Table) {
            if (plain && !cells) block.beforePt = 4, block.afterPt = 10;
            const bool framed = std::ranges::any_of(block.rows, [](const Row& row) {
                return std::ranges::any_of(row.cells, [](const Cell& cell) {
                    return std::ranges::any_of(cell.edges, [](const Edge& edge) { return edge.widthPt > 0; });
                });
            });
            for (auto& row : block.rows) {
                for (auto& cell : row.cells) {
                    if (!framed) {
                        for (auto& edge : cell.edges) edge = {0.5, 0x9A9A9A, 0};
                        if (cell.paddingPt[0] == 0) cell.paddingPt[0] = cell.paddingPt[2] = 2;
                    }
                    dressBlocks(cell.blocks, body, true);
                }
            }
        } else if (plain && !cells) block.afterPt = 8;
    }
}

}

void dressPlain(Document& document) {
    if (document.text.sizePt == 0) document.text.sizePt = 11;
    dressBlocks(document.blocks, document.text.sizePt, false);
}

std::string pictureType(formats::ByteView bytes) {
    const auto text = formats::asText(bytes.first(std::min<std::size_t>(bytes.size(), 512)));
    if (text.starts_with("\x89PNG")) return "image/png";
    if (text.starts_with("\xFF\xD8\xFF")) return "image/jpeg";
    if (text.starts_with("GIF8")) return "image/gif";
    if (text.starts_with("BM")) return "image/bmp";
    if (text.starts_with("RIFF") && text.size() >= 12 && text.substr(8).starts_with("WEBP")) return "image/webp";
    if (text.starts_with("II*") || text.starts_with(std::string_view("MM\0*", 4))) return "image/tiff";
    if (text.starts_with("\xD7\xCD\xC6\x9A") || text.starts_with(std::string_view("\1\0\x9\0", 4))) return "image/wmf";
    if (text.starts_with(std::string_view("\1\0\0\0", 4)) && text.size() >= 44 && text.substr(40).starts_with(" EMF")) return "image/emf";
    if (text.find("<svg") != std::string_view::npos) return "image/svg+xml";
    return {};
}

std::string plainText(const std::vector<Inline>& content) {
    std::string text;
    for (const auto& part : content) {
        if (part.kind == Inline::Kind::Text || part.kind == Inline::Kind::Math || part.kind == Inline::Kind::Image) text += part.text;
        else if (part.kind == Inline::Kind::LineBreak) text += '\n';
    }
    return text;
}

}
