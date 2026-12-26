#include "tools.h"

namespace mt {

void registerPdfTools(ActionRegistry& registry) {
    const std::vector<std::string> pdf{"pdf"};
    const std::vector<std::string> pdfium{"pdfium"}, qpdf{"qpdf"};
    const ActionParam password{.id = "password", .type = "string", .required = true, .secret = true};
    addTool(registry, {.id = "pdf.merge", .keywords = {"join", "объединить", "склеить"}, .fileTypes = pdf, .engines = pdfium, .together = true, .minItems = 2});
    addTool(registry, {.id = "pdf.pictures", .keywords = {"pictures", "альбом", "картинки в pdf"}, .fileTypes = {"png", "jpg", "jpeg", "bmp", "tiff", "tif", "gif"}, .engines = pdfium, .together = true});
    addTool(registry, {.id = "pdf.split", .keywords = {"split", "разделить", "страницы"}, .fileTypes = pdf,
        .params = {{.id = "every", .type = "int", .defaultValue = 1, .min = 1, .max = 500, .step = 1}}, .engines = pdfium});
    addTool(registry, {.id = "pdf.extract", .keywords = {"pages", "вырезать", "страницы"}, .fileTypes = pdf,
        .params = {{.id = "pages", .type = "string", .defaultValue = "1", .required = true}}, .engines = pdfium, .form = true});
    addTool(registry, {.id = "pdf.rotate", .keywords = {"rotate", "повернуть"}, .fileTypes = pdf,
        .params = {{.id = "angle", .type = "choice", .defaultValue = "90", .choices = Json::Array{"90", "180", "270"}}}, .engines = pdfium});
    addTool(registry, {.id = "pdf.compress", .keywords = {"compress", "сжать", "уменьшить"}, .fileTypes = pdf,
        .params = {{.id = "quality", .type = "int", .defaultValue = 75, .min = 20, .max = 95, .step = 5}}, .engines = {"pdfium", "qpdf"}});
    addTool(registry, {.id = "pdf.images", .keywords = {"pictures", "картинки"}, .fileTypes = pdf, .engines = pdfium});
    addTool(registry, {.id = "pdf.watermark", .keywords = {"watermark", "водяной знак"}, .fileTypes = pdf,
        .params = {{.id = "text", .type = "string", .required = true}, {.id = "opacity", .type = "int", .defaultValue = 25, .min = 5, .max = 100, .step = 5, .unit = "%"}},
        .engines = pdfium, .form = true});
    addTool(registry, {.id = "pdf.number", .keywords = {"numbers", "номера", "пронумеровать"}, .fileTypes = pdf,
        .params = {{.id = "first", .type = "int", .defaultValue = 1, .min = 0, .max = 9999, .step = 1}}, .engines = pdfium});
    addTool(registry, {.id = "pdf.protect", .keywords = {"password", "пароль", "защитить"}, .fileTypes = pdf, .params = {password}, .engines = qpdf, .form = true});
    addTool(registry, {.id = "pdf.unprotect", .keywords = {"password", "снять пароль"}, .fileTypes = pdf, .params = {password}, .engines = qpdf, .form = true});
    addTool(registry, {.id = "pdf.repair", .keywords = {"repair", "починить", "исправить"}, .fileTypes = pdf, .engines = qpdf});
    addTool(registry, {.id = "pdf.ocr", .keywords = {"scan", "recognize", "распознать", "скан"}, .fileTypes = pdf, .engines = pdfium});
}

}
