#include "tools.h"

namespace mt {

std::vector<ToolEntry> systemTools() {
    return {
        {"window.topmost", {"topmost", "always on top", "поверх", "закрепить окно"}},
        {"window.opacity", {"opacity", "transparent", "прозрачность"}},
        {"window.zone", {"zones", "layout", "snap", "зоны", "раскладка окон"}},
        {"window.monitor", {"monitor", "display", "монитор", "другой экран"}},
        {"system.awake", {"awake", "sleep", "не спать", "сон"}},
        {"system.shutdown", {"shutdown", "restart", "timer", "выключение", "перезагрузка", "таймер выключения"}},
        {"system.audio", {"audio", "speakers", "headphones", "звук", "наушники", "колонки"}},
        {"system.volume", {"volume", "mixer", "громкость", "микшер"}},
        {"system.mic_mute", {"microphone", "mute", "микрофон", "выключить микрофон"}},
        {"system.processes", {"processes", "task manager", "kill", "процессы", "завершить"}},
        {"system.ports", {"ports", "listening", "порты", "кто занял порт"}},
        {"system.startup", {"startup", "autorun", "автозагрузка"}},
        {"system.environment", {"environment", "path", "переменные среды"}},
        {"system.hosts", {"hosts", "файл hosts"}},
        {"system.info", {"system", "battery", "hardware", "компьютер", "сведения", "батарея"}},
        {"system.network", {"network", "ip", "dns", "ping", "сеть", "адрес"}},
        {"system.wifi", {"wifi", "wi-fi", "password", "пароль сети", "вайфай"}},
    };
}

}
