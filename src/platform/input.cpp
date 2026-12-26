#include "platform_internal.h"

#include <algorithm>

namespace mt::platform {
namespace {

constexpr std::array<WORD, 8> modifiers{
    VK_LSHIFT, VK_RSHIFT, VK_LCONTROL, VK_RCONTROL, VK_LMENU, VK_RMENU, VK_LWIN, VK_RWIN
};
constexpr std::size_t firstMenuModifier = 4;
constexpr WORD unassignedKey = 0xE8;

WORD chordKey(Chord chord) {
    switch (chord) {
    case Chord::Copy: return VK_INSERT;
    case Chord::CopyFallback: return 'C';
    case Chord::Paste: return 'V';
    case Chord::Collapse:
    case Chord::SelectRight: return VK_RIGHT;
    case Chord::Delete: return VK_DELETE;
    default: return VK_LEFT;
    }
}

INPUT event(WORD key, bool up, ULONG_PTR tag) {
    INPUT input{};
    input.type = INPUT_KEYBOARD;
    input.ki.wVk = key;
    input.ki.dwFlags = up ? KEYEVENTF_KEYUP : 0;
    input.ki.dwExtraInfo = tag;
    const auto scan = MapVirtualKeyW(key, MAPVK_VK_TO_VSC_EX);
    input.ki.wScan = static_cast<WORD>(scan & 0xFF);
    if (scan && std::ranges::find(modifiers, key) != modifiers.end()) {
        input.ki.dwFlags |= KEYEVENTF_SCANCODE;
        if ((scan >> 8) == 0xE0) input.ki.dwFlags |= KEYEVENTF_EXTENDEDKEY;
    }
    if (key == VK_LEFT || key == VK_RIGHT || key == VK_DELETE || key == VK_INSERT) input.ki.dwFlags |= KEYEVENTF_EXTENDEDKEY;
    return input;
}

}

KeyState pressedModifiers() {
    KeyState held{};
    for (std::size_t index = 0; index < modifiers.size(); ++index) {
        held[index] = GetAsyncKeyState(modifiers[index]) < 0;
    }
    return held;
}

std::vector<INPUT> chordInputs(Chord chord, unsigned count, KeyState held, ULONG_PTR tag) {
    std::vector<INPUT> inputs;
    if (std::any_of(held.begin() + firstMenuModifier, held.end(), [](bool down) { return down; })) {
        inputs.push_back(event(unassignedKey, false, tag));
        inputs.push_back(event(unassignedKey, true, tag));
    }
    for (std::size_t index = 0; index < modifiers.size(); ++index) {
        if (held[index]) inputs.push_back(event(modifiers[index], true, tag));
    }
    const bool control = chord == Chord::Copy || chord == Chord::CopyFallback || chord == Chord::Paste ||
        chord == Chord::LastWord;
    const bool shift = chord == Chord::LastWord || chord == Chord::SelectLeft || chord == Chord::SelectRight;
    const WORD key = chordKey(chord);
    if (control) inputs.push_back(event(VK_LCONTROL, false, tag));
    if (shift) inputs.push_back(event(VK_LSHIFT, false, tag));
    for (unsigned index = 0; index < count; ++index) {
        inputs.push_back(event(key, false, tag));
        inputs.push_back(event(key, true, tag));
    }
    if (shift) inputs.push_back(event(VK_LSHIFT, true, tag));
    if (control) inputs.push_back(event(VK_LCONTROL, true, tag));
    return inputs;
}

std::vector<INPUT> releasePartial(const std::vector<INPUT>& inputs, std::size_t sent) {
    std::vector<INPUT> held;
    for (std::size_t index = 0; index < sent; ++index) {
        const auto input = inputs[index];
        if (input.ki.dwFlags & KEYEVENTF_KEYUP) {
            std::erase_if(held, [&](const INPUT& down) { return down.ki.wVk == input.ki.wVk; });
        } else {
            held.push_back(input);
        }
    }
    std::ranges::reverse(held);
    for (auto& input : held) input.ki.dwFlags |= KEYEVENTF_KEYUP;
    return held;
}

bool injectChord(Chord chord, unsigned count, ULONG_PTR tag) {
    if (!count || count > 4096) return false;
    auto inputs = chordInputs(chord, count, pressedModifiers(), tag);
    const auto size = static_cast<UINT>(inputs.size());
    const UINT sent = SendInput(size, inputs.data(), sizeof(INPUT));
    if (sent == size) return true;
    auto releases = releasePartial(inputs, sent);
    if (!releases.empty()) SendInput(static_cast<UINT>(releases.size()), releases.data(), sizeof(INPUT));
    return false;
}

}
