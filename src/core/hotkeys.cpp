#include "hotkeys.h"

#include <algorithm>

namespace mt::core {
namespace {

constexpr int maxHotkeyId = 0xBFFF;

struct Change {
    std::string action;
    Hotkey key;
    std::optional<Hotkey> previous;
};

}

Hotkeys::Hotkeys(Register add, Unregister remove) : add_(std::move(add)), remove_(std::move(remove)) {}

bool Hotkeys::attach(HotkeyBinding& binding) {
    if (binding.registered || binding.key.doubleTap || paused_) return true;
    binding.registered = add_(binding.id, binding.key);
    return binding.registered;
}

void Hotkeys::detach(HotkeyBinding& binding) {
    if (binding.registered) remove_(binding.id);
    binding.registered = false;
}

bool Hotkeys::taken(const Hotkey& key) const {
    return std::ranges::find(bindings_, key, &HotkeyBinding::key) != bindings_.end();
}

HotkeyBinding Hotkeys::create(const std::string& action, const Hotkey& key, unsigned interval) {
    nextId_ = nextId_ % maxHotkeyId + 1;
    return {nextId_, action, key, DoubleTapDetector(key.doubleTap ? key.key : 0, interval)};
}

std::vector<HotkeyProblem> Hotkeys::configure(const Json& config, unsigned interval) {
    std::vector<HotkeyProblem> problems;
    std::vector<HotkeyBinding> kept;
    std::vector<Change> changes;
    for (const auto& [action, value] : config.asObject()) {
        const auto old = std::ranges::find(bindings_, action, &HotkeyBinding::action);
        const bool existed = old != bindings_.end();
        const auto key = value.isString() ? parseHotkey(value.asString()) : std::nullopt;
        if (!key) problems.push_back({action, true, existed});
        if (existed && (!key || old->key == *key)) {
            old->detector.configure(old->key.doubleTap ? old->key.key : 0, interval);
            kept.push_back(std::move(*old));
            bindings_.erase(old);
        } else if (key && key->key) {
            changes.push_back({action, *key, existed ? std::optional(old->key) : std::nullopt});
        }
    }
    for (auto& binding : bindings_) detach(binding);
    bindings_ = std::move(kept);
    for (auto& binding : bindings_) {
        if (attach(binding) || std::ranges::find(problems, binding.action, &HotkeyProblem::action) != problems.end()) continue;
        problems.push_back({binding.action});
    }
    std::vector<Change> failed;
    for (const auto& change : changes) {
        auto binding = create(change.action, change.key, interval);
        if (!taken(change.key) && attach(binding)) bindings_.push_back(std::move(binding));
        else failed.push_back(change);
    }
    for (const auto& change : failed) {
        bool restored = false;
        if (change.previous && !taken(*change.previous)) {
            auto binding = create(change.action, *change.previous, interval);
            restored = attach(binding);
            if (restored) bindings_.push_back(std::move(binding));
        }
        problems.push_back({change.action, false, restored});
    }
    return problems;
}

std::vector<HotkeyProblem> Hotkeys::setPaused(bool paused) {
    std::vector<HotkeyProblem> problems;
    paused_ = paused;
    for (auto& binding : bindings_) {
        if (paused_) detach(binding);
        else if (!attach(binding)) problems.push_back({binding.action});
    }
    return problems;
}

const std::string* Hotkeys::action(int id) const {
    const auto binding = std::ranges::find(bindings_, id, &HotkeyBinding::id);
    return binding == bindings_.end() ? nullptr : &binding->action;
}

std::vector<std::string> Hotkeys::onEvent(const InputEvent& event) {
    std::vector<std::string> fired;
    for (auto& binding : bindings_) {
        if (binding.key.doubleTap && binding.detector.onEvent(event) && !paused_) fired.push_back(binding.action);
    }
    return fired;
}

void Hotkeys::clear() {
    for (auto& binding : bindings_) detach(binding);
    bindings_.clear();
}

}
