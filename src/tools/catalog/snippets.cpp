#include "tools.h"

namespace mt {

std::vector<ToolEntry> snippetTools() {
    return {
        {"text.snippets", {"snippets", "templates", "заготовки", "шаблоны"}},
        {"text.snippet_add", {"snippet", "save", "заготовка", "сохранить текст"}},
    };
}

}
