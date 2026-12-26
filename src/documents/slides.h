#pragma once

#include "read.h"
#include "write.h"

namespace mt::documents {

struct SlideFill {
    enum class Kind { None, Solid, Picture };

    Kind kind = Kind::None;
    std::uint32_t color = 0;
    double alpha = 1;
    std::size_t picture = 0;
};

struct SlideLine {
    double widthPt = 0;
    std::uint32_t color = 0;
    double alpha = 1;
    bool dashed = false, startArrow = false, endArrow = false;
};

struct SlideRun {
    std::string text;
    TextStyle style;
    std::string link;
    bool lineBreak = false;
};

struct SlideParagraph {
    std::vector<SlideRun> runs;
    TextStyle base;
    int level = 0;
    Align align = Align::Start;
    std::string bullet;
    std::optional<std::uint32_t> bulletColor;
    bool numbered = false;
    double marginPt = 0, indentPt = 0, beforePt = 0, afterPt = 0, lineFactor = 0;
};

struct SlideCell {
    std::vector<SlideParagraph> paragraphs;
    SlideFill fill;
    std::array<SlideLine, 4> edges;
    std::array<double, 4> insetPt{3.6, 7.2, 3.6, 7.2};
    int columns = 1, rows = 1;
    Align vertical = Align::Start;
};

struct SlideRow {
    std::vector<SlideCell> cells;
    double heightPt = 0;
};

struct SlideShape {
    enum class Kind { Shape, Picture, Table, Group };

    Kind kind = Kind::Shape;
    std::string name, description, placeholder, geometry = "rect";
    double xPt = 0, yPt = 0, widthPt = 0, heightPt = 0, rotation = 0;
    bool flipH = false, flipV = false, wrap = true;
    SlideFill fill;
    SlideLine line;
    std::vector<SlideParagraph> paragraphs;
    Align vertical = Align::Start;
    std::array<double, 4> insetPt{3.6, 7.2, 3.6, 7.2};
    double fontScale = 1, lineReduction = 0, corner = 1.0 / 6;
    std::size_t picture = 0;
    std::array<double, 4> crop{};
    std::vector<SlideRow> rows;
    std::vector<double> columnsPt;
    std::vector<SlideShape> children;
};

struct Slide {
    std::string title;
    SlideFill background{SlideFill::Kind::Solid, 0xFFFFFF};
    std::vector<SlideShape> shapes;
    std::vector<SlideParagraph> notes;
    bool hidden = false;
};

struct Presentation {
    std::string title, author, language;
    double widthPt = 720, heightPt = 540;
    std::vector<Slide> slides;
    std::vector<Picture> pictures;
    std::vector<Notice> notices;

    void notice(std::string key, std::string detail = {});
};

struct SlideOptions {
    ReadOptions read;
    std::size_t maxSlides = 5000;
    std::size_t maxShapes = 200000;
    std::size_t maxDepth = 32;
    std::size_t maxRuns = 2000000;
};

Result<Presentation> readPptx(const std::filesystem::path& path, const SlideOptions& options = {});
Result<Presentation> readOdp(const std::filesystem::path& path, const SlideOptions& options = {});
Result<Presentation> readSlides(const std::filesystem::path& path, const SlideOptions& options = {});
PageMarkup slidesHtml(const Presentation& presentation, bool embedPictures, bool hiddenSlides = false);
Document slidesDocument(const Presentation& presentation, bool hiddenSlides = false);

}
