#include "documents/slides.h"

#include "support.h"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <stop_token>

using namespace mt::documents;
using documents_test::Folder;

namespace {

constexpr std::string_view open = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>";
constexpr std::string_view spaces = " xmlns:a=\"http://schemas.openxmlformats.org/drawingml/2006/main\""
    " xmlns:p=\"http://schemas.openxmlformats.org/presentationml/2006/main\""
    " xmlns:r=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships\"";
constexpr std::string_view odf = " xmlns:office=\"urn:oasis:names:tc:opendocument:xmlns:office:1.0\""
    " xmlns:style=\"urn:oasis:names:tc:opendocument:xmlns:style:1.0\" xmlns:text=\"urn:oasis:names:tc:opendocument:xmlns:text:1.0\""
    " xmlns:draw=\"urn:oasis:names:tc:opendocument:xmlns:drawing:1.0\" xmlns:fo=\"urn:oasis:names:tc:opendocument:xmlns:xsl-fo-compatible:1.0\""
    " xmlns:svg=\"urn:oasis:names:tc:opendocument:xmlns:svg-compatible:1.0\" xmlns:presentation=\"urn:oasis:names:tc:opendocument:xmlns:presentation:1.0\""
    " xmlns:xlink=\"http://www.w3.org/1999/xlink\" xmlns:table=\"urn:oasis:names:tc:opendocument:xmlns:table:1.0\"";

bool close(double left, double right) {
    return std::abs(left - right) < 0.05;
}

std::string png() {
    const unsigned char bytes[]{0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A, 0, 0, 0, 0x0D, 'I', 'H', 'D', 'R', 0, 0, 0, 1, 0, 0, 0, 1, 8, 6, 0, 0, 0, 0x1F,
        0x15, 0xC4, 0x89, 0, 0, 0, 0x0A, 'I', 'D', 'A', 'T', 0x78, 0x9C, 0x63, 0, 1, 0, 0, 5, 0, 1, 0x0D, 0x0A, 0x2D, 0xB4, 0, 0, 0, 0, 'I', 'E', 'N', 'D',
        0xAE, 0x42, 0x60, 0x82};
    return std::string(reinterpret_cast<const char*>(bytes), sizeof bytes);
}

std::string relationship(std::string_view id, std::string_view type, std::string_view target, bool external = false) {
    return "<Relationship Id=\"" + std::string(id) + "\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/" + std::string(type) +
        "\" Target=\"" + std::string(target) + "\"" + (external ? " TargetMode=\"External\"" : "") + "/>";
}

std::string relationships(const std::string& items) {
    return std::string(open) + "<Relationships>" + items + "</Relationships>";
}

std::string placeholder(std::string_view name, std::string_view ph, std::string_view properties, std::string_view body) {
    return "<p:sp><p:nvSpPr><p:cNvPr id=\"9\" name=\"" + std::string(name) + "\"/><p:cNvSpPr/><p:nvPr>" + std::string(ph) + "</p:nvPr></p:nvSpPr><p:spPr>" +
        std::string(properties) + "</p:spPr>" + (body.empty() ? std::string{} : "<p:txBody><a:bodyPr/>" + std::string(body) + "</p:txBody>") + "</p:sp>";
}

std::string frame(std::int64_t x, std::int64_t y, std::int64_t width, std::int64_t height) {
    return std::format("<a:xfrm><a:off x=\"{}\" y=\"{}\"/><a:ext cx=\"{}\" cy=\"{}\"/></a:xfrm>", x, y, width, height);
}

std::vector<std::pair<std::string, std::string>> pptxParts(const std::string& firstSlide) {
    const std::string bullet = "\xE2\x80\xA2", dash = "\xE2\x80\x93";
    return {
        {"_rels/.rels", relationships(relationship("r1", "officeDocument", "ppt/presentation.xml"))},
        {"ppt/presentation.xml", std::string(open) + "<p:presentation" + std::string(spaces) + "><p:sldIdLst><p:sldId id=\"256\" r:id=\"s1\"/>"
            "<p:sldId id=\"257\" r:id=\"s2\"/></p:sldIdLst><p:sldSz cx=\"9144000\" cy=\"6858000\"/><p:defaultTextStyle><a:defPPr><a:defRPr lang=\"ru-RU\"/>"
            "</a:defPPr></p:defaultTextStyle></p:presentation>"},
        {"ppt/_rels/presentation.xml.rels", relationships(relationship("m", "slideMaster", "slideMasters/slideMaster1.xml") +
            relationship("s1", "slide", "slides/slide1.xml") + relationship("s2", "slide", "slides/slide2.xml"))},
        {"ppt/theme/theme1.xml", std::string(open) + "<a:theme" + std::string(spaces) + "><a:themeElements><a:clrScheme name=\"c\"><a:dk1><a:sysClr val=\"windowText\" "
            "lastClr=\"000000\"/></a:dk1><a:lt1><a:sysClr val=\"window\" lastClr=\"FFFFFF\"/></a:lt1><a:accent1><a:srgbClr val=\"112233\"/></a:accent1></a:clrScheme>"
            "<a:fontScheme name=\"f\"><a:majorFont><a:latin typeface=\"Georgia\"/></a:majorFont><a:minorFont><a:latin typeface=\"Verdana\"/></a:minorFont>"
            "</a:fontScheme></a:themeElements></a:theme>"},
        {"ppt/slideMasters/slideMaster1.xml", std::string(open) + "<p:sldMaster" + std::string(spaces) + "><p:cSld><p:bg><p:bgPr><a:solidFill><a:srgbClr val=\"EEEEEE\"/>"
            "</a:solidFill></p:bgPr></p:bg><p:spTree>" + placeholder("MasterTitle", "<p:ph type=\"title\"/>", frame(457200, 274638, 8229600, 1143000), "") +
            "<p:sp><p:nvSpPr><p:cNvPr id=\"3\" name=\"Band\"/><p:cNvSpPr/><p:nvPr/></p:nvSpPr><p:spPr>" + frame(0, 6350000, 9144000, 508000) +
            "<a:solidFill><a:schemeClr val=\"accent1\"/></a:solidFill></p:spPr></p:sp></p:spTree></p:cSld><p:clrMap bg1=\"lt1\" tx1=\"dk1\" bg2=\"lt2\" tx2=\"dk2\" "
            "accent1=\"accent1\"/><p:txStyles><p:titleStyle><a:lvl1pPr algn=\"ctr\"><a:defRPr sz=\"4400\"><a:solidFill><a:schemeClr val=\"tx1\"/></a:solidFill>"
            "<a:latin typeface=\"+mj-lt\"/></a:defRPr></a:lvl1pPr></p:titleStyle><p:bodyStyle><a:lvl1pPr marL=\"342900\" indent=\"-342900\"><a:buChar char=\"" + bullet +
            "\"/><a:defRPr sz=\"3200\"/></a:lvl1pPr><a:lvl2pPr marL=\"742950\"><a:buChar char=\"" + dash + "\"/><a:defRPr sz=\"2400\"/></a:lvl2pPr></p:bodyStyle>"
            "<p:otherStyle/></p:txStyles></p:sldMaster>"},
        {"ppt/slideMasters/_rels/slideMaster1.xml.rels", relationships(relationship("t", "theme", "../theme/theme1.xml"))},
        {"ppt/slideLayouts/slideLayout1.xml", std::string(open) + "<p:sldLayout" + std::string(spaces) + "><p:cSld><p:spTree>" +
            placeholder("LayoutTitle", "<p:ph type=\"title\"/>", frame(914400, 457200, 7315200, 1371600), "") +
            placeholder("LayoutBody", "<p:ph idx=\"1\"/>", frame(457200, 1600200, 8229600, 4525963), "") + "</p:spTree></p:cSld></p:sldLayout>"},
        {"ppt/slideLayouts/_rels/slideLayout1.xml.rels", relationships(relationship("m", "slideMaster", "../slideMasters/slideMaster1.xml"))},
        {"ppt/slides/slide1.xml", std::string(open) + "<p:sld" + std::string(spaces) + "><p:cSld><p:spTree>" + firstSlide + "</p:spTree></p:cSld></p:sld>"},
        {"ppt/slides/_rels/slide1.xml.rels", relationships(relationship("l", "slideLayout", "../slideLayouts/slideLayout1.xml") +
            relationship("i1", "image", "../media/image1.png") + relationship("l1", "hyperlink", "https://example.com", true) +
            relationship("l2", "hyperlink", "javascript:alert(1)", true) + relationship("n", "notesSlide", "../notesSlides/notesSlide1.xml"))},
        {"ppt/notesSlides/notesSlide1.xml", std::string(open) + "<p:notes" + std::string(spaces) + "><p:cSld><p:spTree>" +
            placeholder("Notes", "<p:ph type=\"body\" idx=\"1\"/>", "", "<a:p><a:r><a:t>Say hi</a:t></a:r></a:p>") + "</p:spTree></p:cSld></p:notes>"},
        {"ppt/slides/slide2.xml", std::string(open) + "<p:sld" + std::string(spaces) + " show=\"0\"><p:cSld><p:spTree>" +
            placeholder("Hidden", "", frame(0, 0, 1270000, 1270000), "<a:p><a:r><a:t>Hidden</a:t></a:r></a:p>") + "</p:spTree></p:cSld></p:sld>"},
        {"ppt/slides/_rels/slide2.xml.rels", relationships(relationship("l", "slideLayout", "../slideLayouts/slideLayout1.xml"))},
        {"ppt/media/image1.png", png()}};
}

std::string sampleSlide() {
    return placeholder("Title", "<p:ph type=\"title\"/>", "", "<a:p><a:r><a:rPr lang=\"ru-RU\"/><a:t>Hello</a:t></a:r></a:p>") +
        "<p:sp><p:nvSpPr><p:cNvPr id=\"3\" name=\"Body\"/><p:cNvSpPr/><p:nvPr><p:ph idx=\"1\"/></p:nvPr></p:nvSpPr><p:spPr/><p:txBody><a:bodyPr>"
        "<a:normAutofit fontScale=\"90000\"/></a:bodyPr><a:p><a:r><a:t>One</a:t></a:r></a:p><a:p><a:pPr lvl=\"1\"/><a:r><a:rPr b=\"1\"/><a:t>Two</a:t></a:r></a:p>"
        "<a:p><a:pPr><a:buAutoNum type=\"arabicParenR\"/></a:pPr><a:r><a:t>Three</a:t></a:r></a:p><a:p><a:pPr><a:buAutoNum type=\"arabicParenR\"/></a:pPr>"
        "<a:r><a:rPr><a:hlinkClick r:id=\"l1\"/></a:rPr><a:t>Four</a:t></a:r><a:r><a:rPr><a:hlinkClick r:id=\"l2\"/></a:rPr><a:t>Five</a:t></a:r></a:p>"
        "</p:txBody></p:sp>"
        "<p:sp><p:nvSpPr><p:cNvPr id=\"4\" name=\"Box\"/><p:cNvSpPr/><p:nvPr/></p:nvSpPr><p:spPr><a:xfrm rot=\"5400000\"><a:off x=\"914400\" y=\"914400\"/>"
        "<a:ext cx=\"1828800\" cy=\"914400\"/></a:xfrm><a:prstGeom prst=\"ellipse\"/><a:solidFill><a:srgbClr val=\"FF0000\"><a:alpha val=\"50000\"/></a:srgbClr>"
        "</a:solidFill><a:ln w=\"25400\"><a:solidFill><a:schemeClr val=\"accent1\"/></a:solidFill></a:ln></p:spPr></p:sp>"
        "<p:pic><p:nvPicPr><p:cNvPr id=\"5\" name=\"Pic\" descr=\"Logo\"/><p:cNvPicPr/><p:nvPr/></p:nvPicPr><p:blipFill><a:blip r:embed=\"i1\"/>"
        "<a:srcRect l=\"10000\"/></p:blipFill><p:spPr>" + frame(0, 0, 1270000, 1270000) + "</p:spPr></p:pic>"
        "<p:grpSp><p:nvGrpSpPr><p:cNvPr id=\"6\" name=\"Group\"/><p:cNvGrpSpPr/><p:nvPr/></p:nvGrpSpPr><p:grpSpPr><a:xfrm><a:off x=\"2540000\" y=\"2540000\"/>"
        "<a:ext cx=\"1270000\" cy=\"1270000\"/><a:chOff x=\"0\" y=\"0\"/><a:chExt cx=\"2540000\" cy=\"2540000\"/></a:xfrm></p:grpSpPr>"
        "<p:sp><p:nvSpPr><p:cNvPr id=\"7\" name=\"Inner\"/><p:cNvSpPr/><p:nvPr/></p:nvSpPr><p:spPr>" + frame(1270000, 0, 1270000, 1270000) +
        "<a:solidFill><a:srgbClr val=\"00FF00\"/></a:solidFill></p:spPr></p:sp></p:grpSp>"
        "<p:graphicFrame><p:nvGraphicFramePr><p:cNvPr id=\"8\" name=\"Table\"/><p:cNvGraphicFramePr/><p:nvPr/></p:nvGraphicFramePr>"
        "<p:xfrm><a:off x=\"0\" y=\"5080000\"/><a:ext cx=\"2540000\" cy=\"508000\"/></p:xfrm><a:graphic><a:graphicData uri=\"http://schemas.openxmlformats.org/drawingml/2006/table\">"
        "<a:tbl><a:tblPr firstRow=\"1\" bandRow=\"1\"><a:tableStyleId>{5C22544A-7EE6-4342-B048-85BDC9FD1C3A}</a:tableStyleId></a:tblPr><a:tblGrid>"
        "<a:gridCol w=\"1270000\"/><a:gridCol w=\"1270000\"/></a:tblGrid><a:tr h=\"254000\"><a:tc><a:txBody><a:bodyPr/><a:p><a:r><a:t>A</a:t></a:r></a:p></a:txBody></a:tc>"
        "<a:tc><a:txBody><a:bodyPr/><a:p><a:r><a:t>B</a:t></a:r></a:p></a:txBody></a:tc></a:tr><a:tr h=\"254000\"><a:tc gridSpan=\"2\"><a:txBody><a:bodyPr/>"
        "<a:p><a:r><a:t>C</a:t></a:r></a:p></a:txBody></a:tc><a:tc hMerge=\"1\"><a:txBody><a:bodyPr/><a:p/></a:txBody></a:tc></a:tr></a:tbl></a:graphicData>"
        "</a:graphic></p:graphicFrame>"
        "<p:graphicFrame><p:nvGraphicFramePr><p:cNvPr id=\"10\" name=\"Chart\"/><p:cNvGraphicFramePr/><p:nvPr/></p:nvGraphicFramePr>"
        "<p:xfrm><a:off x=\"0\" y=\"0\"/><a:ext cx=\"1\" cy=\"1\"/></p:xfrm><a:graphic><a:graphicData uri=\"http://schemas.openxmlformats.org/drawingml/2006/chart\"/>"
        "</a:graphic></p:graphicFrame>";
}

const SlideShape* named(const Slide& slide, std::string_view name) {
    for (const auto& shape : slide.shapes) {
        if (shape.name == name) return &shape;
    }
    return nullptr;
}

bool hasNotice(const std::vector<Notice>& notices, std::string_view key) {
    return std::ranges::any_of(notices, [&](const Notice& notice) { return notice.key == key; });
}

Presentation readSample(const Folder& folder) {
    documents_test::writeZip(folder / L"a.pptx", pptxParts(sampleSlide()));
    auto presentation = readPptx(folder / L"a.pptx");
    MT_CHECK(presentation);
    return std::move(*presentation);
}

std::vector<std::pair<std::string, std::string>> odpParts() {
    const std::string bullet = "\xE2\x97\x8F", dash = "\xE2\x80\x93";
    return {
        {"mimetype", "application/vnd.oasis.opendocument.presentation"},
        {"styles.xml", std::string(open) + "<office:document-styles" + std::string(odf) + "><office:styles>"
            "<style:default-style style:family=\"graphic\"><style:text-properties fo:font-size=\"18pt\"/></style:default-style>"
            "<style:style style:name=\"Default-title\" style:family=\"presentation\"><style:graphic-properties draw:fill=\"none\" draw:textarea-vertical-align=\"middle\"/>"
            "<style:text-properties fo:font-size=\"44pt\" fo:color=\"#333333\"/></style:style>"
            "<style:style style:name=\"Default-outline1\" style:family=\"presentation\"><style:graphic-properties draw:fill=\"none\"><text:list-style style:name=\"Lx\">"
            "<text:list-level-style-bullet text:level=\"1\" text:bullet-char=\"" + bullet + "\"><style:list-level-properties text:space-before=\"0.3cm\" "
            "text:min-label-width=\"0.9cm\"/></text:list-level-style-bullet><text:list-level-style-bullet text:level=\"2\" text:bullet-char=\"" + dash + "\"/>"
            "</text:list-style></style:graphic-properties><style:text-properties fo:font-size=\"32pt\"/></style:style>"
            "<style:style style:name=\"Default-outline2\" style:family=\"presentation\" style:parent-style-name=\"Default-outline1\"><style:text-properties fo:font-size=\"28pt\"/>"
            "</style:style></office:styles><office:automatic-styles><style:page-layout style:name=\"PM1\"><style:page-layout-properties fo:page-width=\"28cm\" "
            "fo:page-height=\"15.75cm\"/></style:page-layout><style:style style:name=\"gr2\" style:family=\"graphic\"><style:graphic-properties draw:fill=\"solid\" "
            "draw:fill-color=\"#00ff00\" draw:stroke=\"none\"/></style:style></office:automatic-styles><office:master-styles><style:master-page style:name=\"Default\" "
            "style:page-layout-name=\"PM1\"><draw:frame presentation:class=\"title\" svg:x=\"1cm\" svg:y=\"1cm\" svg:width=\"2cm\" svg:height=\"1cm\"><draw:text-box/>"
            "</draw:frame><draw:rect draw:name=\"Band\" draw:style-name=\"gr2\" svg:x=\"0cm\" svg:y=\"15cm\" svg:width=\"28cm\" svg:height=\"0.75cm\"/></style:master-page>"
            "</office:master-styles></office:document-styles>"},
        {"content.xml", std::string(open) + "<office:document-content" + std::string(odf) + "><office:automatic-styles>"
            "<style:style style:name=\"dp1\" style:family=\"drawing-page\"><style:drawing-page-properties draw:fill=\"solid\" draw:fill-color=\"#102030\"/></style:style>"
            "<style:style style:name=\"dp2\" style:family=\"drawing-page\"><style:drawing-page-properties presentation:visibility=\"hidden\"/></style:style>"
            "<style:style style:name=\"pr1\" style:family=\"presentation\" style:parent-style-name=\"Default-title\"/>"
            "<style:style style:name=\"pr2\" style:family=\"presentation\" style:parent-style-name=\"Default-outline1\"/>"
            "<style:style style:name=\"gr1\" style:family=\"graphic\"><style:graphic-properties draw:fill=\"solid\" draw:fill-color=\"#ff0000\" draw:stroke=\"solid\" "
            "svg:stroke-width=\"0.1cm\" svg:stroke-color=\"#0000ff\"/></style:style>"
            "<style:style style:name=\"T1\" style:family=\"text\"><style:text-properties fo:font-weight=\"bold\"/></style:style>"
            "<text:list-style style:name=\"L2\"><text:list-level-style-number text:level=\"1\" style:num-format=\"1\" style:num-suffix=\".\"/></text:list-style>"
            "</office:automatic-styles><office:body><office:presentation>"
            "<draw:page draw:name=\"p1\" draw:style-name=\"dp1\" draw:master-page-name=\"Default\">"
            "<draw:frame draw:name=\"Title\" presentation:style-name=\"pr1\" presentation:class=\"title\" svg:x=\"2cm\" svg:y=\"1cm\" svg:width=\"24cm\" svg:height=\"3cm\">"
            "<draw:text-box><text:p>Hello <text:span text:style-name=\"T1\">ODP</text:span></text:p></draw:text-box></draw:frame>"
            "<draw:frame draw:name=\"Outline\" presentation:style-name=\"pr2\" presentation:class=\"outline\" svg:x=\"2cm\" svg:y=\"5cm\" svg:width=\"24cm\" svg:height=\"8cm\">"
            "<draw:text-box><text:list><text:list-item><text:p>One</text:p><text:list><text:list-item><text:p>Two</text:p></text:list-item></text:list></text:list-item>"
            "</text:list><text:list text:style-name=\"L2\"><text:list-item><text:p>First</text:p></text:list-item><text:list-item><text:p>Second<text:s text:c=\"2\"/>end "
            "<text:a xlink:href=\"https://example.org\">link</text:a></text:p></text:list-item></text:list></draw:text-box></draw:frame>"
            "<draw:custom-shape draw:style-name=\"gr1\" draw:name=\"Shape\" svg:x=\"1cm\" svg:y=\"1cm\" svg:width=\"2.54cm\" svg:height=\"1.27cm\"><text:p>In shape</text:p>"
            "<draw:enhanced-geometry draw:type=\"isosceles-triangle\"/></draw:custom-shape>"
            "<draw:frame draw:name=\"Img\" svg:x=\"0cm\" svg:y=\"0cm\" svg:width=\"1cm\" svg:height=\"1cm\"><draw:image xlink:href=\"Pictures/a.png\"/></draw:frame>"
            "<draw:frame presentation:class=\"outline\" presentation:placeholder=\"true\" svg:x=\"0cm\" svg:y=\"0cm\" svg:width=\"1cm\" svg:height=\"1cm\"><draw:text-box/></draw:frame>"
            "<draw:frame draw:name=\"Tbl\" svg:x=\"0cm\" svg:y=\"10cm\" svg:width=\"4cm\" svg:height=\"2cm\"><table:table><table:table-column table:number-columns-repeated=\"2\"/>"
            "<table:table-row><table:table-cell table:number-columns-spanned=\"2\"><text:p>Cell</text:p></table:table-cell><table:covered-table-cell/></table:table-row>"
            "</table:table></draw:frame>"
            "<presentation:notes><draw:frame presentation:class=\"notes\" svg:x=\"0cm\" svg:y=\"0cm\" svg:width=\"1cm\" svg:height=\"1cm\"><draw:text-box><text:p>Note text</text:p>"
            "</draw:text-box></draw:frame></presentation:notes></draw:page>"
            "<draw:page draw:name=\"p2\" draw:style-name=\"dp2\" draw:master-page-name=\"Default\"><draw:frame draw:name=\"Hidden\" svg:x=\"0cm\" svg:y=\"0cm\" "
            "svg:width=\"5cm\" svg:height=\"1cm\"><draw:text-box><text:p>Hidden</text:p></draw:text-box></draw:frame></draw:page>"
            "</office:presentation></office:body></office:document-content>"},
        {"Pictures/a.png", png()}};
}

}

MT_TEST(pptx_reads_layout_master_theme_and_text) {
    const Folder folder;
    const auto presentation = readSample(folder);
    MT_EQ(presentation.slides.size(), 2u);
    MT_CHECK(close(presentation.widthPt, 720) && close(presentation.heightPt, 540));
    MT_EQ(presentation.language, "ru-RU");
    const auto& slide = presentation.slides[0];
    MT_EQ(slide.title, "Hello");
    MT_CHECK(!slide.hidden && presentation.slides[1].hidden);
    MT_EQ(slide.background.color, 0xEEEEEEu);
    MT_EQ(slide.shapes.front().name, "Band");
    MT_EQ(slide.shapes.front().fill.color, 0x112233u);
    MT_CHECK(named(slide, "MasterTitle") == nullptr && named(slide, "LayoutBody") == nullptr);

    const auto* title = named(slide, "Title");
    MT_CHECK(title);
    MT_CHECK(close(title->xPt, 72) && close(title->yPt, 36) && close(title->widthPt, 576));
    MT_EQ(title->placeholder, "title");
    MT_CHECK(title->vertical == Align::Center);
    const auto& heading = title->paragraphs.at(0);
    MT_CHECK(heading.align == Align::Center);
    MT_CHECK(close(heading.runs.at(0).style.sizePt, 44));
    MT_EQ(heading.runs[0].style.font, "Georgia");
    MT_EQ(heading.runs[0].style.color.value_or(1), 0u);

    const auto* body = named(slide, "Body");
    MT_CHECK(body);
    MT_CHECK(close(body->xPt, 36) && close(body->fontScale, 0.9));
    MT_EQ(body->paragraphs.size(), 4u);
    MT_EQ(body->paragraphs[0].bullet, "\xE2\x80\xA2");
    MT_CHECK(close(body->paragraphs[0].runs.at(0).style.sizePt, 32));
    MT_EQ(body->paragraphs[0].runs[0].style.font, "Verdana");
    MT_CHECK(close(body->paragraphs[0].marginPt, 27) && close(body->paragraphs[0].indentPt, -27));
    MT_EQ(body->paragraphs[1].level, 1);
    MT_EQ(body->paragraphs[1].bullet, "\xE2\x80\x93");
    MT_CHECK(close(body->paragraphs[1].runs.at(0).style.sizePt, 24) && body->paragraphs[1].runs[0].style.bold);
    MT_EQ(body->paragraphs[2].bullet, "1)");
    MT_CHECK(body->paragraphs[2].numbered);
    MT_EQ(body->paragraphs[3].bullet, "2)");
    MT_EQ(body->paragraphs[3].runs.at(0).link, "https://example.com");
    MT_EQ(body->paragraphs[3].runs.at(1).link, "");

    const auto* box = named(slide, "Box");
    MT_CHECK(box);
    MT_EQ(box->geometry, "ellipse");
    MT_CHECK(close(box->xPt, 72) && close(box->yPt, 72) && close(box->widthPt, 144) && close(box->heightPt, 72) && close(box->rotation, 90));
    MT_EQ(box->fill.color, 0xFF0000u);
    MT_CHECK(close(box->fill.alpha, 0.5));
    MT_CHECK(close(box->line.widthPt, 2));
    MT_EQ(box->line.color, 0x112233u);

    const auto* picture = named(slide, "Pic");
    MT_CHECK(picture && picture->kind == SlideShape::Kind::Picture);
    MT_EQ(picture->picture, 0u);
    MT_EQ(picture->description, "Logo");
    MT_CHECK(close(picture->crop[0], 0.1));
    MT_EQ(presentation.pictures.size(), 1u);
    MT_EQ(presentation.pictures[0].type, "image/png");

    const auto* group = named(slide, "Group");
    MT_CHECK(group && group->kind == SlideShape::Kind::Group && group->children.size() == 1);
    MT_CHECK(close(group->children[0].xPt, 250) && close(group->children[0].widthPt, 50));

    const auto* table = named(slide, "Table");
    MT_CHECK(table == nullptr);
    const auto found = std::ranges::find_if(slide.shapes, [](const SlideShape& shape) { return shape.kind == SlideShape::Kind::Table; });
    MT_CHECK(found != slide.shapes.end());
    MT_EQ(found->rows.size(), 2u);
    MT_EQ(found->rows[0].cells.size(), 2u);
    MT_EQ(found->rows[1].cells.size(), 1u);
    MT_EQ(found->rows[1].cells[0].columns, 2);
    MT_EQ(found->columnsPt.size(), 2u);
    MT_EQ(found->rows[0].cells[0].fill.color, 0x112233u);
    MT_EQ(found->rows[0].cells[0].paragraphs.at(0).runs.at(0).style.color.value_or(0), 0xFFFFFFu);
    MT_CHECK(found->rows[0].cells[0].paragraphs[0].runs[0].style.bold);

    MT_CHECK(hasNotice(presentation.notices, "notice.documents.charts"));
    MT_EQ(slide.notes.at(0).runs.at(0).text, "Say hi");
}

MT_TEST(slides_html_places_shapes_and_skips_hidden_slides) {
    const Folder folder;
    const auto presentation = readSample(folder);
    const auto embedded = slidesHtml(presentation, true);
    MT_CHECK(embedded.html.find("@page{size:720pt 540pt;margin:0}") != std::string::npos);
    MT_CHECK(embedded.html.find("left:72pt;top:72pt;width:144pt;height:72pt;transform:rotate(90deg)") != std::string::npos);
    MT_CHECK(embedded.html.find("data:image/png;base64,iVBOR") != std::string::npos);
    MT_CHECK(embedded.html.find("href=\"https://example.com\"") != std::string::npos);
    MT_CHECK(embedded.html.find("javascript") == std::string::npos);
    MT_CHECK(embedded.html.find("background:#eeeeee") != std::string::npos);
    MT_CHECK(embedded.html.find("Hidden") == std::string::npos);
    MT_CHECK(embedded.files.empty());
    const auto all = slidesHtml(presentation, false, true);
    MT_CHECK(all.html.find("Hidden") != std::string::npos);
    MT_EQ(all.files.size(), 1u);
    MT_EQ(all.files[0].name, "picture1.png");
    MT_CHECK(all.html.find("src=\"picture1.png\"") != std::string::npos);
}

MT_TEST(slides_document_keeps_text_lists_pictures_and_notes) {
    const Folder folder;
    const auto document = slidesDocument(readSample(folder));
    MT_CHECK(!document.blocks.empty());
    MT_CHECK(document.blocks[0].kind == Block::Kind::Heading);
    MT_EQ(plainText(document.blocks[0].content), "Hello");
    const auto one = std::ranges::find_if(document.blocks, [](const Block& block) { return plainText(block.content) == "One"; });
    MT_CHECK(one != document.blocks.end() && one->item && one->item->marker == "\xE2\x80\xA2");
    const auto note = std::ranges::find_if(document.blocks, [](const Block& block) { return plainText(block.content) == "Say hi"; });
    MT_CHECK(note != document.blocks.end() && note->quote == 1);
    MT_CHECK(std::ranges::any_of(document.blocks, [](const Block& block) { return block.kind == Block::Kind::Table; }));
    MT_EQ(document.pictures.size(), 1u);
    MT_CHECK(hasNotice(document.notices, "notice.documents.slides_text"));
    MT_CHECK(std::ranges::none_of(document.blocks, [](const Block& block) { return plainText(block.content) == "Hidden"; }));
}

MT_TEST(odp_reads_styles_lists_shapes_pictures_and_tables) {
    const Folder folder;
    documents_test::writeZip(folder / L"a.odp", odpParts());
    const auto result = readOdp(folder / L"a.odp");
    MT_CHECK(result);
    const auto& presentation = *result;
    MT_EQ(presentation.slides.size(), 2u);
    MT_CHECK(close(presentation.widthPt, 793.7) && close(presentation.heightPt, 446.46));
    const auto& slide = presentation.slides[0];
    MT_EQ(slide.title, "Hello ODP");
    MT_EQ(slide.background.color, 0x102030u);
    MT_CHECK(presentation.slides[1].hidden);
    MT_EQ(presentation.slides[1].background.color, 0xFFFFFFu);
    MT_EQ(slide.shapes.front().name, "Band");
    MT_EQ(slide.shapes.front().fill.color, 0x00FF00u);

    const auto* title = named(slide, "Title");
    MT_CHECK(title && title->vertical == Align::Center);
    MT_CHECK(close(title->xPt, 56.69) && close(title->widthPt, 680.31));
    MT_EQ(title->paragraphs.at(0).runs.size(), 2u);
    MT_EQ(title->paragraphs[0].runs[0].text, "Hello ");
    MT_CHECK(close(title->paragraphs[0].runs[0].style.sizePt, 44) && title->paragraphs[0].runs[1].style.bold);
    MT_EQ(title->paragraphs[0].runs[0].style.color.value_or(0), 0x333333u);

    const auto* outline = named(slide, "Outline");
    MT_CHECK(outline);
    MT_EQ(outline->paragraphs.size(), 4u);
    MT_EQ(outline->paragraphs[0].bullet, "\xE2\x97\x8F");
    MT_CHECK(close(outline->paragraphs[0].runs.at(0).style.sizePt, 32) && close(outline->paragraphs[0].marginPt, 34.02));
    MT_EQ(outline->paragraphs[1].level, 1);
    MT_EQ(outline->paragraphs[1].bullet, "\xE2\x80\x93");
    MT_CHECK(close(outline->paragraphs[1].runs.at(0).style.sizePt, 28));
    MT_EQ(outline->paragraphs[2].bullet, "1.");
    MT_EQ(outline->paragraphs[3].bullet, "2.");
    MT_EQ(outline->paragraphs[3].runs.at(0).text, "Second  end ");
    MT_EQ(outline->paragraphs[3].runs.at(1).link, "https://example.org");

    const auto* shape = named(slide, "Shape");
    MT_CHECK(shape);
    MT_EQ(shape->geometry, "triangle");
    MT_EQ(shape->fill.color, 0xFF0000u);
    MT_CHECK(close(shape->line.widthPt, 2.83) && shape->line.color == 0x0000FFu);
    MT_CHECK(close(shape->widthPt, 72) && close(shape->xPt, 28.35));
    MT_EQ(shape->paragraphs.at(0).runs.at(0).text, "In shape");
    MT_CHECK(close(shape->paragraphs[0].runs[0].style.sizePt, 18));

    const auto* image = named(slide, "Img");
    MT_CHECK(image && image->kind == SlideShape::Kind::Picture && image->picture == 0);
    MT_EQ(presentation.pictures.size(), 1u);

    const auto* table = named(slide, "Tbl");
    MT_CHECK(table && table->kind == SlideShape::Kind::Table);
    MT_EQ(table->rows.size(), 1u);
    MT_EQ(table->rows[0].cells.size(), 1u);
    MT_EQ(table->rows[0].cells[0].columns, 2);
    MT_EQ(table->columnsPt.size(), 2u);
    MT_CHECK(close(table->columnsPt[0], 56.69));
    MT_EQ(table->rows[0].cells[0].paragraphs.at(0).runs.at(0).text, "Cell");

    MT_EQ(slide.shapes.size(), 6u);
    MT_EQ(slide.notes.at(0).runs.at(0).text, "Note text");
}

MT_TEST(read_slides_picks_the_format_and_refuses_other_files) {
    const Folder folder;
    documents_test::writeZip(folder / L"a.pptx", pptxParts(sampleSlide()));
    documents_test::writeZip(folder / L"b.odp", odpParts());
    documents_test::writeZip(folder / L"c.zip", {{"a.txt", "text"}});
    MT_CHECK(readSlides(folder / L"a.pptx"));
    const auto odp = readSlides(folder / L"b.odp");
    MT_CHECK(odp && odp->slides.size() == 2);
    MT_EQ(readSlides(folder / L"c.zip").error().key, "error.documents.not_slides");
    MT_EQ(readPptx(folder / L"b.odp").error().key, "error.documents.not_slides");
    {
        std::ofstream file(folder / L"d.txt", std::ios::binary);
        file << "plain text, not a presentation";
    }
    MT_EQ(readSlides(folder / L"d.txt").error().key, "error.documents.not_slides");
    {
        std::ofstream file(folder / L"e.ppt", std::ios::binary);
        file << "\xD0\xCF\x11\xE0\xA1\xB1\x1A\xE1 old";
    }
    MT_EQ(readSlides(folder / L"e.ppt").error().key, "error.documents.old_or_locked_slides");
}

MT_TEST(slide_limits_depth_and_cancel_are_enforced) {
    const Folder folder;
    documents_test::writeZip(folder / L"a.pptx", pptxParts(sampleSlide()));
    SlideOptions few;
    few.maxSlides = 1;
    const auto limited = readPptx(folder / L"a.pptx", few);
    MT_CHECK(limited && limited->slides.size() == 1);
    MT_CHECK(hasNotice(limited->notices, "notice.documents.slides_limit"));

    std::string nested;
    for (int at = 0; at < 40; ++at) nested += "<p:grpSp><p:nvGrpSpPr><p:cNvPr id=\"1\" name=\"g\"/><p:cNvGrpSpPr/><p:nvPr/></p:nvGrpSpPr><p:grpSpPr/>";
    for (int at = 0; at < 40; ++at) nested += "</p:grpSp>";
    documents_test::writeZip(folder / L"deep.pptx", pptxParts(nested));
    MT_EQ(readPptx(folder / L"deep.pptx").error().key, "error.documents.too_complex");

    std::stop_source source;
    source.request_stop();
    SlideOptions stopped;
    stopped.read.stop = source.get_token();
    MT_EQ(readPptx(folder / L"a.pptx", stopped).error().key, std::string(mt::formats::cancelledKey));
}
