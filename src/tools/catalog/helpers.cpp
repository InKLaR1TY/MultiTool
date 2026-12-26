#include "tools.h"

namespace mt {

std::vector<ToolEntry> helperTools() {
    return {
        {"help.calc", {"calculator", "калькулятор", "посчитать"}},
        {"help.units", {"units", "convert", "единицы", "перевести"}},
        {"help.currency", {"currency", "rate", "dollar", "валюта", "курс", "доллар"}},
        {"help.dates", {"dates", "time zone", "даты", "часовой пояс", "сколько дней"}},
        {"help.timer", {"timer", "countdown", "таймер", "отсчёт"}},
        {"help.stopwatch", {"stopwatch", "lap", "секундомер", "круг"}},
        {"help.pomodoro", {"pomodoro", "focus", "помодоро", "фокус"}},
        {"help.reminders", {"reminder", "напоминание", "напомнить"}},
        {"help.notes", {"notes", "заметки", "записать"}},
        {"help.qr", {"qr", "barcode", "куар", "штрихкод"}},
        {"help.random", {"random", "dice", "coin", "случайный", "жребий", "монетка"}},
    };
}

}
