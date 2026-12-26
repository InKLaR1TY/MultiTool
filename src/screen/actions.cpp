#include "actions.h"

namespace mt {

void registerScreenActions(ActionRegistry& registry) {
    const auto none = [](const ActionContext&, const Json&) { return ActionResult{false, {}, "error.action.context", {}}; };
    const auto add = [&](std::string id, std::vector<std::string> keywords, std::vector<ActionParam> params = {}, std::vector<std::string> engines = {}) {
        ActionInfo info;
        info.id = info.icon = std::move(id);
        info.keywords = std::move(keywords);
        info.params = std::move(params);
        info.engines = std::move(engines);
        info.host = info.id.starts_with("clip.") ? "clip" : "screen";
        info.result = "none";
        registry.add(std::move(info), none);
    };
    ActionParam delay;
    delay.id = "delay";
    delay.type = "choice";
    delay.defaultValue = "0";
    delay.choices = Json::Array{"0", "3", "5", "10"};
    delay.unit = "s";
    ActionParam format;
    format.id = "format";
    format.type = "choice";
    format.defaultValue = "mp4";
    format.choices = Json::Array{"mp4", "gif"};
    add("screen.region", {"screenshot", "скриншот", "снимок", "область"}, {delay});
    add("screen.window", {"screenshot", "скриншот", "снимок", "окно"}, {delay});
    add("screen.full", {"screenshot", "скриншот", "снимок", "экран"}, {delay});
    add("screen.scroll", {"scroll", "long", "прокрутка", "длинный снимок"});
    add("screen.text", {"ocr", "распознать", "текст с экрана"});
    add("screen.code", {"qr", "barcode", "штрихкод", "куар"});
    add("screen.color", {"color", "picker", "пипетка", "цвет"});
    add("screen.ruler", {"ruler", "measure", "линейка", "измерить"});
    add("screen.lens", {"zoom", "magnifier", "лупа", "увеличить"});
    add("screen.record", {"record", "video", "запись", "видео", "gif"}, {format});
    add("screen.pin", {"pin", "закрепить", "поверх окон"});
    add("clip.history", {"clipboard", "history", "буфер", "история"});
    add("clip.next", {"queue", "paste", "очередь", "вставить следующий"});
    add("clip.pause", {"pause", "не записывать", "пауза"});
    add("clip.clear", {"clear", "очистить"});
}

}
