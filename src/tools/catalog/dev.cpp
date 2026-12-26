#include "tools.h"

namespace mt {

std::vector<ToolEntry> devTools() {
    return {
        {"dev.json", {"json", "format", "validate", "форматировать", "проверить"}},
        {"dev.xml", {"xml", "format", "форматировать"}},
        {"dev.sql", {"sql", "query", "format", "запрос", "форматировать"}},
        {"dev.encode", {"base64", "url", "html", "unicode", "decode", "кодировать", "декодировать"}},
        {"dev.jwt", {"jwt", "token", "токен"}},
        {"dev.uuid", {"uuid", "guid", "идентификатор"}},
        {"dev.password", {"password", "generate", "пароль", "создать пароль"}},
        {"dev.hash", {"hash", "md5", "sha256", "хеш"}},
        {"dev.time", {"unix", "timestamp", "время", "метка времени"}},
        {"dev.cron", {"cron", "schedule", "расписание"}},
        {"dev.radix", {"binary", "hex", "octal", "двоичная", "системы счисления"}},
        {"dev.color", {"color", "contrast", "hex", "rgb", "цвет", "контраст"}},
        {"dev.markdown", {"markdown", "preview", "просмотр", "разметка"}},
        {"dev.server", {"server", "localhost", "http", "сервер", "папка по сети"}},
        {"dev.http", {"http", "request", "api", "rest", "запрос"}},
    };
}

}
