#include "tools.h"

namespace mt {

void registerImageTools(ActionRegistry& registry) {
    const std::vector<std::string> pictures{"png", "jpg", "jpeg", "webp", "bmp", "tiff", "tif", "gif", "heic", "heif", "avif", "jxl", "tga", "psd", "jp2"};
    const std::vector<std::string> magick{"imagemagick"};
    addTool(registry, {.id = "image.resize", .keywords = {"resize", "scale", "размер", "уменьшить"}, .fileTypes = pictures,
        .params = {{.id = "size", .type = "choice", .defaultValue = "1920", .choices = Json::Array{"640", "1280", "1920", "2560", "3840", "50%", "25%"}}}, .engines = magick});
    addTool(registry, {.id = "image.compress", .keywords = {"compress", "сжать", "вес"}, .fileTypes = {"png", "jpg", "jpeg", "webp", "avif", "jxl"},
        .params = {{.id = "quality", .type = "int", .defaultValue = 75, .min = 20, .max = 95, .step = 5}}, .engines = magick});
    addTool(registry, {.id = "image.rotate", .keywords = {"rotate", "flip", "повернуть", "отразить"}, .fileTypes = pictures,
        .params = {{.id = "turn", .type = "choice", .defaultValue = "90", .choices = Json::Array{"90", "180", "270", "mirror"}}}, .engines = magick});
    addTool(registry, {.id = "image.crop", .keywords = {"crop", "кадрировать", "обрезать", "поля"}, .fileTypes = pictures,
        .params = {{.id = "area", .type = "string", .required = true}}, .engines = magick, .form = true});
    addTool(registry, {.id = "image.watermark", .keywords = {"watermark", "caption", "водяной знак", "подпись"}, .fileTypes = pictures,
        .params = {{.id = "text", .type = "string", .required = true}, {.id = "place", .type = "choice", .defaultValue = "corner", .choices = Json::Array{"corner", "center"}},
            {.id = "opacity", .type = "int", .defaultValue = 60, .min = 5, .max = 100, .step = 5}}, .engines = magick, .form = true});
    addTool(registry, {.id = "image.join", .keywords = {"join", "collage", "склеить", "объединить"}, .fileTypes = pictures,
        .params = {{.id = "side", .type = "choice", .defaultValue = "down", .choices = Json::Array{"down", "right"}}}, .engines = magick, .together = true, .minItems = 2});
    addTool(registry, {.id = "image.clean", .keywords = {"metadata", "exif", "gps", "метаданные", "геолокация"}, .fileTypes = pictures, .engines = magick});
    addTool(registry, {.id = "image.background", .keywords = {"background", "cut out", "transparent", "фон", "вырезать", "прозрачный"}, .fileTypes = pictures,
        .params = {{.id = "fill", .type = "choice", .defaultValue = "none", .choices = Json::Array{"none", "white", "black"}}}, .engines = {"u2netp"}});
    addTool(registry, {.id = "image.text", .keywords = {"ocr", "text", "распознать", "текст"}, .fileTypes = pictures, .engines = magick});
}

}
