#include "odt_rtf_common.h"

#include "docx_write_detail.h"

#include <map>

namespace mt::documents {
namespace {

using namespace office_formats;

constexpr std::string_view writeKey = "error.documents.write_rtf";

int twips(double points, double low = -31680, double high = 31680) {
    return static_cast<int>(std::lround(std::clamp(bounded(points), low, high) * 20));
}

void escape(std::string& out, std::string_view text) {
    for (std::size_t at = 0; at < text.size();) {
        const auto letter = formats::detail::readUtf8(text, at);
        at += letter.length;
        const char32_t code = letter.code;
        if (code == '\\' || code == '{' || code == '}') {
            out += '\\';
            out += static_cast<char>(code);
        } else if (code == '\t') out += "\\tab ";
        else if (code == '\n') out += "\\line ";
        else if (code < 0x20) continue;
        else if (code < 0x80) out += static_cast<char>(code);
        else if (code == 0xA0) out += "\\~";
        else if (code < 0x10000) out += std::format("\\u{}?", static_cast<int>(static_cast<std::int16_t>(static_cast<std::uint16_t>(code))));
        else {
            const auto rest = code - 0x10000;
            out += std::format("\\u{}?\\u{}?", static_cast<int>(static_cast<std::int16_t>(static_cast<std::uint16_t>(0xD800 + (rest >> 10)))),
                static_cast<int>(static_cast<std::int16_t>(static_cast<std::uint16_t>(0xDC00 + (rest & 0x3FF)))));
        }
    }
}

std::string escaped(std::string_view text) {
    std::string out;
    escape(out, text);
    return out;
}

int languageCode(std::string_view language) {
    constexpr std::pair<std::string_view, int> known[]{{"ru", 1049}, {"en", 1033}, {"uk", 1058}, {"de", 1031}, {"fr", 1036}, {"es", 3082},
        {"it", 1040}, {"pl", 1045}, {"be", 1059}, {"kk", 1087}, {"cs", 1029}};
    if (language == "en-GB") return 2057;
    const auto base = language.substr(0, language.find('-'));
    for (const auto& [name, code] : known) if (base == name) return code;
    return 0;
}

struct ListInfo {
    int number = 0;
    std::array<std::optional<std::pair<bool, int>>, 9> levels;
};

class RtfWriter {
public:
    RtfWriter(const Document& document, Converted& result, std::stop_token token) : document_(document), result_(result), stop_(token) {
        font(document.text.font.empty() ? "Times New Roman" : document.text.font);
        font("Courier New");
    }

    std::string write() {
        const auto& page = document_.page;
        std::string sections;
        const auto part = [&](std::string_view name, const std::vector<Block>& values) {
            if (values.empty()) return;
            sections += "{\\" + std::string(name) + " ";
            blocks(sections, values, 1, false);
            sections += "}\n";
        };
        part("header", document_.header);
        part("footer", document_.footer);
        if (page.ownFirst) {
            part("headerf", document_.firstHeader);
            part("footerf", document_.firstFooter);
        }
        std::string body;
        blocks(body, document_.blocks, 0, false);

        std::string out = "{\\rtf1\\ansi\\ansicpg1252\\deff0\\uc1";
        if (const auto code = languageCode(document_.language)) out += std::format("\\deflang{}", code);
        out += "\n{\\fonttbl";
        for (std::size_t at = 0; at < fonts_.size(); ++at) out += std::format("{{\\f{}\\fnil\\fcharset0 {};}}", at, escaped(fonts_[at]));
        out += "}\n{\\colortbl;";
        for (const auto shade : colors_) out += std::format("\\red{}\\green{}\\blue{};", shade >> 16 & 255, shade >> 8 & 255, shade & 255);
        out += "}\n{\\stylesheet{\\s0 Normal;}";
        for (int level = 1; level <= 6; ++level) out += std::format("{{\\s{0}\\outlinelevel{1}\\keepn\\b\\fs{2} heading {0};}}", level, level - 1, headingSize(level) * 2);
        out += "}\n";
        if (!lists_.empty()) {
            out += "{\\*\\listtable";
            for (const auto& [id, info] : lists_) {
                out += std::format("{{\\list\\listtemplateid{}\\listhybrid", 1000 + info.number);
                for (std::size_t level = 0; level < info.levels.size(); ++level) {
                    const auto own = info.levels[level].value_or(std::pair{level > 0 && info.levels[0] && info.levels[0]->first, 1});
                    const auto indent = 720 * static_cast<int>(level + 1);
                    if (own.first) {
                        out += std::format("{{\\listlevel\\levelnfc0\\levelnfcn0\\leveljc0\\leveljcn0\\levelfollow0\\levelstartat{}"
                            "{{\\leveltext\\'02\\'{:02x}.;}}{{\\levelnumbers\\'01;}}\\fi-360\\li{}\\lin{}}}", own.second, level, indent, indent);
                    } else {
                        out += std::format("{{\\listlevel\\levelnfc23\\levelnfcn23\\leveljc0\\leveljcn0\\levelfollow0\\levelstartat1"
                            "{{\\leveltext\\'01\\u8226 ?;}}{{\\levelnumbers;}}\\fi-360\\li{}\\lin{}}}", indent, indent);
                    }
                }
                out += std::format("{{\\listname ;}}\\listid{}}}", 1000 + info.number);
            }
            out += "}\n{\\*\\listoverridetable";
            for (const auto& [id, info] : lists_) out += std::format("{{\\listoverride\\listid{0}\\listoverridecount0\\ls{1}}}", 1000 + info.number, info.number);
            out += "}\n";
        }
        if (!document_.title.empty() || !document_.author.empty()) {
            out += "{\\info";
            if (!document_.title.empty()) out += "{\\title " + escaped(document_.title) + "}";
            if (!document_.author.empty()) out += "{\\author " + escaped(document_.author) + "}";
            out += "}\n";
        }
        out += std::format("\\paperw{}\\paperh{}\\margl{}\\margr{}\\margt{}\\margb{}\\headery{}\\footery{}",
            twips(page.widthPt, 36, 20000), twips(page.heightPt, 36, 20000), twips(page.leftPt, 0, 5000), twips(page.rightPt, 0, 5000),
            twips(page.topPt, 0, 5000), twips(page.bottomPt, 0, 5000), twips(page.headerPt, 0, 5000), twips(page.footerPt, 0, 5000));
        if (page.widthPt > page.heightPt) out += "\\landscape";
        out += "\\sectd";
        if (page.firstNumber) out += std::format("\\pgnstarts{}\\pgnrestart", std::clamp(*page.firstNumber, 0, 999999));
        if (page.ownFirst) out += "\\titlepg";
        out += "\n" + sections + body + "}";
        return out;
    }

private:
    static int headingSize(int level) {
        constexpr int sizes[]{20, 16, 14, 13, 12, 12};
        return sizes[std::clamp(level, 1, 6) - 1];
    }

    int font(const std::string& name) {
        for (std::size_t at = 0; at < fonts_.size(); ++at) if (fonts_[at] == name) return static_cast<int>(at);
        limit(fonts_.size() >= 4096);
        fonts_.push_back(name.substr(0, 128));
        return static_cast<int>(fonts_.size() - 1);
    }

    int color(std::uint32_t value) {
        value &= 0xFFFFFF;
        for (std::size_t at = 0; at < colors_.size(); ++at) if (colors_[at] == value) return static_cast<int>(at + 1);
        limit(colors_.size() >= 4096);
        colors_.push_back(value);
        return static_cast<int>(colors_.size());
    }

    void count() { limit(++nodes_ > maxNodes); }

    void blocks(std::string& out, const std::vector<Block>& values, std::size_t depth, bool cell, bool lastInCell = false) {
        limit(depth > maxDepth);
        for (std::size_t at = 0; at < values.size(); ++at) {
            stop(stop_);
            count();
            const bool last = lastInCell && at + 1 == values.size();
            const auto& block = values[at];
            if (block.kind == Block::Kind::Table) {
                if (cell) {
                    lost(result_, "notice.documents.lost_nested_tables");
                    std::vector<Block> flat;
                    for (const auto& row : block.rows) for (const auto& own : row.cells) for (const auto& inner : own.blocks) if (inner.kind != Block::Kind::Table) flat.push_back(inner);
                    if (flat.empty()) flat.emplace_back();
                    blocks(out, flat, depth + 1, true, last);
                } else table(out, block, depth);
                continue;
            }
            paragraph(out, block, cell, last ? "\\cell" : "\\par", depth);
        }
    }

    void paragraph(std::string& out, const Block& block, bool cell, std::string_view end, std::size_t depth) {
        out += "\\pard\\plain";
        if (cell) out += "\\intbl";
        if (block.kind == Block::Kind::Heading) {
            const auto level = std::clamp(block.level, 1, 6);
            out += std::format("\\s{}\\outlinelevel{}\\keepn\\sb240\\sa120", level, level - 1);
        }
        switch (block.align) {
        case Align::Center: out += "\\qc"; break;
        case Align::End: out += "\\qr"; break;
        case Align::Justify: out += "\\qj"; break;
        default: break;
        }
        std::string marker;
        if (block.item) {
            auto& info = lists_[block.item->list];
            if (info.number == 0) info.number = static_cast<int>(lists_.size());
            const auto level = static_cast<std::size_t>(std::clamp(block.item->level, 0, 8));
            if (!info.levels[level]) info.levels[level] = std::pair{block.item->ordered, block.item->number};
            out += std::format("\\ls{}\\ilvl{}\\fi-360\\li{}", info.number, level, 720 * static_cast<int>(level + 1));
            marker = !block.item->marker.empty() ? block.item->marker : block.item->ordered ? std::to_string(block.item->number) + "." : "\xe2\x80\xa2";
        } else {
            const double left = block.leftPt + 36.0 * std::clamp(block.quote, 0, 20);
            if (left != 0) out += std::format("\\li{}", twips(left));
            if (block.firstPt != 0) out += std::format("\\fi{}", twips(block.firstPt));
        }
        if (block.rightPt != 0) out += std::format("\\ri{}", twips(block.rightPt));
        if (block.beforePt > 0) out += std::format("\\sb{}", twips(block.beforePt, 0));
        if (block.afterPt > 0) out += std::format("\\sa{}", twips(block.afterPt, 0));
        if (block.lineFactor > 0) out += std::format("\\sl{}\\slmult1", std::lround(std::clamp(block.lineFactor, 0.1, 10.0) * 240));
        else if (block.linePt > 0) out += std::format("\\sl-{}\\slmult0", twips(block.linePt, 0));
        else if (block.minimumLinePt > 0) out += std::format("\\sl{}\\slmult0", twips(block.minimumLinePt, 0));
        if (block.keepWithNext) out += "\\keepn";
        if (block.pageBreakBefore) out += "\\pagebb";
        if (block.background) out += std::format("\\cbpat{}", color(*block.background));
        constexpr std::array<std::pair<std::string_view, std::size_t>, 4> sides{{{"t", 0}, {"l", 3}, {"b", 2}, {"r", 1}}};
        for (const auto& [side, index] : sides) {
            const auto& own = block.edges[index];
            if (own.widthPt > 0) out += std::format("\\brdr{}\\brdrs\\brdrw{}\\brdrcf{}\\brsp{}", side, twips(own.widthPt, 1, 255), color(own.color), twips(own.spacePt, 0, 31));
        }
        if (block.kind == Block::Kind::Rule) out += "\\brdrb\\brdrs\\brdrw10\\brsp20\\fs12";
        if (block.kind == Block::Kind::Heading) out += std::format("\\b\\fs{}", headingSize(block.level) * 2);
        else if (block.kind == Block::Kind::Code) out += "\\f1\\fs20";
        else if (document_.text.sizePt > 0) out += std::format("\\fs{}", std::lround(std::clamp(document_.text.sizePt, 1.0, 1000.0) * 2));
        out += ' ';
        if (!marker.empty()) out += "{\\listtext " + escaped(marker) + "\\tab}";
        inlines(out, block.content, depth, block.kind == Block::Kind::Code);
        out += std::string(end) + "\n";
    }

    std::string runStyle(const TextStyle& style, bool code) {
        std::string props;
        if (style.bold) props += "\\b";
        if (style.italic) props += "\\i";
        if (style.underline) props += "\\ul";
        if (style.strike) props += "\\strike";
        if (style.smallCaps) props += "\\scaps";
        if (style.script == Script::Superscript) props += "\\super";
        else if (style.script == Script::Subscript) props += "\\sub";
        if (style.sizePt > 0) props += std::format("\\fs{}", std::lround(std::clamp(style.sizePt, 1.0, 1000.0) * 2));
        if (!style.font.empty()) props += std::format("\\f{}", font(style.font));
        else if (style.code && !code) props += "\\f1";
        if (style.color) props += std::format("\\cf{}", color(*style.color));
        if (style.background) props += std::format("\\chcbpat{}", color(*style.background));
        return props;
    }

    void inlines(std::string& out, const std::vector<Inline>& content, std::size_t depth, bool code) {
        std::string openLink;
        for (const auto& part : content) {
            stop(stop_);
            count();
            const std::string wanted = part.kind != Inline::Kind::Anchor && part.kind != Inline::Kind::Note && safeLink(part.link) ? part.link : std::string();
            if (!part.link.empty() && wanted.empty() && part.kind != Inline::Kind::Anchor) lost(result_, "notice.documents.lost_links");
            if (wanted != openLink) {
                if (!openLink.empty()) out += "}}";
                openLink = wanted;
                if (!openLink.empty()) {
                    std::string target = openLink;
                    std::string instruction = "HYPERLINK ";
                    if (target.starts_with('#')) {
                        instruction += "\\\\l ";
                        target.erase(0, 1);
                    }
                    std::string quoted;
                    for (const char letter : target) quoted += letter == '"' ? std::string("%22") : std::string(1, letter);
                    out += "{\\field{\\*\\fldinst " + instruction + "\"" + escaped(quoted) + "\"}{\\fldrslt ";
                }
            }
            const auto props = runStyle(part.style, code);
            switch (part.kind) {
            case Inline::Kind::Text:
            case Inline::Kind::Math:
                if (part.text.empty()) break;
                if (part.kind == Inline::Kind::Math) lost(result_, "notice.documents.lost_formulas");
                out += "{" + props;
                if (!props.empty()) out += ' ';
                escape(out, part.text);
                out += "}";
                break;
            case Inline::Kind::LineBreak: out += "\\line "; break;
            case Inline::Kind::PageBreak: out += "\\page "; break;
            case Inline::Kind::Anchor:
                if (!part.text.empty()) {
                    const auto name = escaped(part.text.substr(0, 40));
                    out += "{\\*\\bkmkstart " + name + "}{\\*\\bkmkend " + name + "}";
                }
                break;
            case Inline::Kind::PageNumber: out += "{" + props + "{\\field{\\*\\fldinst PAGE}{\\fldrslt 1}}}"; break;
            case Inline::Kind::PageCount: out += "{" + props + "{\\field{\\*\\fldinst NUMPAGES}{\\fldrslt 1}}}"; break;
            case Inline::Kind::Note:
                if (part.index >= document_.notes.size()) break;
                if (inNote_) {
                    lost(result_, "notice.documents.lost_nested_notes");
                    break;
                }
                inNote_ = true;
                out += "{\\super\\chftn}{\\footnote{\\super\\chftn} ";
                blocks(out, document_.notes[part.index].empty() ? std::vector<Block>(1) : document_.notes[part.index], depth + 1, false);
                out += "}";
                inNote_ = false;
                break;
            case Inline::Kind::Image:
                picture(out, part);
                break;
            }
        }
        if (!openLink.empty()) out += "}}";
    }

    void picture(std::string& out, const Inline& part) {
        if (part.index >= document_.pictures.size()) return;
        const auto& source = document_.pictures[part.index];
        auto type = pictureType(source.bytes);
        const formats::Bytes* bytes = &source.bytes;
        std::optional<Picture> converted;
        double width = 0, height = 0;
        if (type != "image/emf" && type != "image/wmf") {
            auto prepared = docx_text_detail::wordPicture(source, stop_);
            if (prepared.converted) {
                converted = std::move(prepared.converted);
                bytes = &converted->bytes;
                type = converted->type;
            }
            width = prepared.widthPt;
            height = prepared.heightPt;
        }
        std::string kind;
        std::size_t skip = 0;
        if (type == "image/png") kind = "\\pngblip";
        else if (type == "image/jpeg") kind = "\\jpegblip";
        else if (type == "image/emf") kind = "\\emfblip";
        else if (type == "image/wmf") kind = "\\wmetafile8";
        else if (type == "image/bmp" && bytes->size() > 14) {
            kind = "\\dibitmap0";
            skip = 14;
        }
        if (kind.empty() || bytes->size() <= skip) {
            lost(result_, "notice.documents.lost_pictures");
            return;
        }
        double wantWidth = part.widthPt, wantHeight = part.heightPt;
        if (wantWidth <= 0 && wantHeight <= 0) {
            wantWidth = width > 0 ? width : 144;
            wantHeight = height > 0 ? height : 108;
        } else if (wantWidth <= 0) wantWidth = height > 0 ? wantHeight * width / height : wantHeight;
        else if (wantHeight <= 0) wantHeight = width > 0 ? wantWidth * height / width : wantWidth;
        const double pixelsWide = width > 0 ? width / 0.75 : wantWidth / 0.75;
        const double pixelsHigh = height > 0 ? height / 0.75 : wantHeight / 0.75;
        out += std::format("{{\\*\\shppict{{\\pict{}\\picw{}\\pich{}\\picwgoal{}\\pichgoal{}\n", kind, std::lround(std::clamp(pixelsWide, 1.0, 32768.0)),
            std::lround(std::clamp(pixelsHigh, 1.0, 32768.0)), twips(wantWidth, 1, 80000), twips(wantHeight, 1, 80000));
        constexpr std::string_view digits = "0123456789abcdef";
        limit(bytes->size() > maxContent / 2);
        out.reserve(out.size() + bytes->size() * 2 + bytes->size() / 64 + 8);
        for (std::size_t at = skip; at < bytes->size(); ++at) {
            const auto value = (*bytes)[at];
            out += digits[value >> 4];
            out += digits[value & 15];
            if ((at - skip) % 64 == 63) out += '\n';
        }
        out += "}}";
    }

    void table(std::string& out, const Block& block, std::size_t depth) {
        if (block.rows.empty()) return;
        TableGrid grid;
        std::vector<std::vector<GridSlot>> slots;
        std::size_t columns = 0;
        for (const auto& row : block.rows) {
            slots.push_back(grid.row(row));
            columns = std::max(columns, slots.back().size());
        }
        if (columns == 0) return;
        const double textWidth = std::max(36.0, document_.page.widthPt - document_.page.leftPt - document_.page.rightPt);
        std::vector<double> widths(columns, textWidth / static_cast<double>(columns));
        if (block.columnsPt.size() == columns && std::ranges::all_of(block.columnsPt, [](double width) { return width > 0; })) widths = block.columnsPt;
        for (std::size_t rowIndex = 0; rowIndex < block.rows.size(); ++rowIndex) {
            stop(stop_);
            const auto& row = block.rows[rowIndex];
            const auto& rowSlots = slots[rowIndex];
            std::string definition = "\\trowd\\trgaph108\\trleft0";
            if (row.header) definition += "\\trhdr";
            if (row.heightPt > 0) definition += std::format("\\trrh{}", twips(row.heightPt, 0, 31680));
            std::string cells;
            double right = 0;
            for (std::size_t column = 0; column < columns; ++column) {
                count();
                const GridSlot slot = column < rowSlots.size() ? rowSlots[column] : GridSlot{};
                right += std::clamp(widths[column], 1.0, 4000.0);
                if (!slot.cell) {
                    cells += "\\pard\\intbl\\cell\n";
                } else {
                    const auto& own = *slot.cell;
                    const bool across = slot.start != column;
                    if (across) definition += "\\clmrg";
                    else if (column + 1 < rowSlots.size() && rowSlots[column + 1].cell == slot.cell) definition += "\\clmgf";
                    if (slot.continued) definition += "\\clvmrg";
                    else if (own.rows > 1) definition += "\\clvmgf";
                    if (own.vertical == Align::Center) definition += "\\clvertalc";
                    else if (own.vertical == Align::End) definition += "\\clvertalb";
                    constexpr std::array<std::pair<std::string_view, std::size_t>, 4> sides{{{"t", 0}, {"l", 3}, {"b", 2}, {"r", 1}}};
                    for (const auto& [side, index] : sides) {
                        const auto& edge = own.edges[index];
                        if (edge.widthPt > 0) definition += std::format("\\clbrdr{}\\brdrs\\brdrw{}\\brdrcf{}", side, twips(edge.widthPt, 1, 255), color(edge.color));
                    }
                    if (own.background) definition += std::format("\\clcbpat{}", color(*own.background));
                    if (slot.continued || across || own.blocks.empty()) cells += "\\pard\\intbl\\cell\n";
                    else blocks(cells, own.blocks, depth + 1, true, true);
                }
                definition += std::format("\\cellx{}", twips(right, 0, 63360));
            }
            out += definition + "\n" + cells + definition + "\\row\n";
        }
        out += "\\pard\\plain\n";
    }

    const Document& document_;
    Converted& result_;
    std::stop_token stop_;
    std::vector<std::string> fonts_;
    std::vector<std::uint32_t> colors_;
    std::map<std::uint32_t, ListInfo> lists_;
    std::size_t nodes_ = 0;
    bool inNote_ = false;
};

}

Result<Converted> writeRtf(const Document& document, const std::filesystem::path& output, const ConvertOptions& options) {
    try {
        stop(options.stop);
        Converted result;
        result.notices = document.notices;
        const auto text = RtfWriter(document, result, options.stop).write();
        stop(options.stop);
        auto file = take(formats::OutputFile::create(output), writeKey);
        require(file->write(formats::asBytes(text)), writeKey);
        result.output = take(file->commit(), writeKey);
        return result;
    } catch (Failure& failure) {
        return std::move(failure.error);
    } catch (const Error& error) {
        return error;
    } catch (const std::bad_alloc&) {
        return Error{"error.documents.odt_rtf_limit", {}};
    }
}

}
