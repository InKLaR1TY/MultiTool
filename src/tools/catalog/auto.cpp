#include "tools.h"

namespace mt {

std::vector<ToolEntry> automationTools() {
    return {
        {"auto.chains", {"chain", "steps", "workflow", "цепочка", "шаги", "несколько действий"}},
        {"auto.commands", {"command", "script", "program", "команда", "скрипт", "своё действие"}},
        {"auto.triggers", {"trigger", "schedule", "watch folder", "событие", "расписание", "следить за папкой"}},
        {"text.autolayout", {"auto layout", "punto", "keyboard", "автораскладка", "раскладка сама", "пунто"}},
        {"media.download", {"download", "youtube", "video", "link", "скачать", "видео по ссылке", "ютуб"}},
    };
}

}
