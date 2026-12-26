#include "tools.h"

namespace mt {

void registerArchiveTools(ActionRegistry& registry) {
    const std::vector<std::string> archives{"zip", "7z", "rar", "tar", "gz", "tgz", "bz2", "tbz2", "tbz", "xz", "txz", "zst", "tzst", "iso", "001"};
    const ActionParam password{.id = "password", .type = "string", .secret = true};
    addTool(registry, {.id = "archive.extract", .keywords = {"extract", "unzip", "распаковать", "извлечь"}, .fileTypes = archives, .params = {password}});
    addTool(registry, {.id = "archive.create", .keywords = {"zip", "archive", "архив", "сжать", "упаковать"},
        .params = {{.id = "format", .type = "choice", .defaultValue = "zip", .choices = Json::Array{"zip", "7z", "tar", "tgz", "txz"}}},
        .together = true});
    addTool(registry, {.id = "archive.lock", .keywords = {"password", "encrypt", "пароль", "зашифровать"},
        .params = {{.id = "format", .type = "choice", .defaultValue = "7z", .choices = Json::Array{"7z", "zip"}},
            {.id = "password", .type = "string", .required = true, .secret = true}},
        .engines = {"7zip-extra"}, .form = true, .together = true});
    addTool(registry, {.id = "archive.test", .keywords = {"check", "проверить"}, .fileTypes = archives, .params = {password}});
}

}
