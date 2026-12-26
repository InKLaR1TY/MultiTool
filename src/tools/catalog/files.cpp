#include "tools.h"

namespace mt {

std::vector<ToolEntry> fileTools() {
    return {
        {"file.rename", {"rename", "batch", "переименовать", "имена", "массовое"}},
        {"file.duplicates", {"duplicates", "same", "дубли", "дубликаты", "одинаковые"}},
        {"file.large", {"large", "big", "крупные", "большие файлы"}},
        {"file.empty_folders", {"empty", "folders", "пустые папки"}},
        {"file.disk", {"disk", "space", "size", "место", "диск", "размер папок"}},
        {"file.verify", {"verify", "checksum", "сверить", "контрольная сумма"}},
        {"file.split", {"split", "parts", "разбить", "части"}},
        {"file.join", {"join", "merge", "собрать", "склеить"}},
        {"file.dates", {"dates", "modified", "created", "даты", "время файла"}},
        {"file.lockers", {"locked", "in use", "unlock", "delete busy", "task manager", "занят", "кто держит", "заблокирован", "не удаляется", "освободить", "процесс"}},
        {"file.paths", {"path", "copy", "путь", "скопировать путь"}},
        {"file.listing", {"list", "contents", "список", "содержимое папки"}},
        {"file.sort", {"sort", "organize", "разложить", "по папкам", "по датам"}},
        {"file.rules", {"rules", "downloads", "правила", "загрузки"}},
        {"file.encrypt", {"encrypt", "password", "зашифровать", "пароль"}},
        {"file.decrypt", {"decrypt", "password", "расшифровать", "пароль"}},
        {"file.clean_temp", {"clean", "temp", "cache", "очистить", "временные файлы", "мусор"}},
    };
}

}
