#pragma once

#include "input.h"
#include "json.h"

#include <functional>
#include <string>
#include <vector>

namespace mt::core {

struct HotkeyBinding {
    int id = 0;
    std::string action;
    Hotkey key;
    DoubleTapDetector detector;
    bool registered = false;
};

struct HotkeyProblem {
    std::string action;
    bool invalid = false;
    bool kept = false;
};

class Hotkeys {
public:
    using Register = std::function<bool(int id, const Hotkey& key)>;
    using Unregister = std::function<void(int id)>;

    Hotkeys(Register add, Unregister remove);
    std::vector<HotkeyProblem> configure(const Json& config, unsigned interval);
    std::vector<HotkeyProblem> setPaused(bool paused);
    const std::string* action(int id) const;
    std::vector<std::string> onEvent(const InputEvent& event);
    void clear();

private:
    bool attach(HotkeyBinding& binding);
    void detach(HotkeyBinding& binding);
    bool taken(const Hotkey& key) const;
    HotkeyBinding create(const std::string& action, const Hotkey& key, unsigned interval);

    Register add_;
    Unregister remove_;
    std::vector<HotkeyBinding> bindings_;
    int nextId_ = 0;
    bool paused_ = false;
};

}
