#pragma once

#include "platform_internal.h"

namespace mt::platform {

struct LayoutUndo {
    std::string before;
    std::string after;
    std::vector<int> element;
    int caret = -1;
    unsigned left = 0;
    HKL layout = nullptr;
};

WinHandle recordLayoutUndo(FocusTarget target, const LayoutUndo& entry);
std::optional<LayoutUndo> takeLayoutUndo(FocusTarget target);
void requestLayout(FocusTarget target, HKL layout);
HKL layoutForText(std::wstring_view text, HKL current);

}
