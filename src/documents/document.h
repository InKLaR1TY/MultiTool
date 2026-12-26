#pragma once

#include "formats/io.h"

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace mt::documents {

using formats::Error;
using formats::Result;

enum class Script { None, Superscript, Subscript };
enum class Align { Start, Center, End, Justify };

struct TextStyle {
    bool bold = false, italic = false, underline = false, strike = false, code = false, smallCaps = false;
    Script script = Script::None;
    std::optional<std::uint32_t> color, background;
    double sizePt = 0;
    std::string font;
    bool operator==(const TextStyle&) const = default;
};

struct Inline {
    enum class Kind { Text, LineBreak, PageBreak, Image, Note, Math, PageNumber, PageCount, Anchor };

    Kind kind = Kind::Text;
    std::string text;
    std::string mathml;
    std::string link;
    TextStyle style;
    std::size_t index = 0;
    double widthPt = 0, heightPt = 0;
};

struct ListItem {
    int level = 0;
    bool ordered = false;
    int number = 1;
    std::string marker;
    std::uint32_t list = 0;
};

struct Edge {
    double widthPt = 0;
    std::uint32_t color = 0;
    double spacePt = 0;
    bool operator==(const Edge&) const = default;
};

struct Block;

struct Cell {
    std::vector<Block> blocks;
    int columns = 1, rows = 1;
    std::optional<std::uint32_t> background;
    std::array<Edge, 4> edges;
    std::array<double, 4> paddingPt{0, 5.4, 0, 5.4};
    Align vertical = Align::Start;
};

struct Row {
    std::vector<Cell> cells;
    bool header = false;
    double heightPt = 0;
};

struct Block {
    enum class Kind { Paragraph, Heading, Table, Code, Rule };

    Kind kind = Kind::Paragraph;
    int level = 0;
    int quote = 0;
    std::vector<Inline> content;
    std::optional<ListItem> item;
    Align align = Align::Start;
    double leftPt = 0, rightPt = 0, firstPt = 0, beforePt = 0, afterPt = 0;
    double lineFactor = 0, linePt = 0, minimumLinePt = 0;
    std::optional<std::uint32_t> background;
    bool pageBreakBefore = false, keepWithNext = false, leaderTab = false;
    std::array<Edge, 4> edges;
    std::vector<Row> rows;
    std::vector<double> columnsPt;
};

struct Picture {
    std::string name;
    std::string type;
    formats::Bytes bytes;
};

struct Page {
    double widthPt = 595.3, heightPt = 841.9, topPt = 56.7, rightPt = 42.5, bottomPt = 56.7, leftPt = 85, headerPt = 35.4, footerPt = 35.4;
    std::optional<int> firstNumber;
    bool ownFirst = false;
};

struct Notice {
    std::string key;
    std::string detail;
    bool operator==(const Notice&) const = default;
};

struct Document {
    std::string title, author, language;
    TextStyle text;
    bool hyphenation = false;
    Page page;
    std::vector<Block> blocks, header, footer, firstHeader, firstFooter;
    std::vector<std::vector<Block>> notes;
    std::vector<Picture> pictures;
    std::vector<Notice> notices;

    void notice(std::string key, std::string detail = {});
    std::size_t addPicture(Picture picture);
};

bool safeMathElement(std::string_view name);
bool safeMathAttribute(std::string_view name);
void dressPlain(Document& document);
std::string pictureType(formats::ByteView bytes);
std::string plainText(const std::vector<Inline>& content);

}
