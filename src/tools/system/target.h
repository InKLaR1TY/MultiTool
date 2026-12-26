#pragma once

#include "common.h"

namespace mt::system {

bool shellWindow(HWND window);
HWND checkedWindow(HWND window);
HWND chosenWindow(const Json& input);
void requireControl(HWND window);
std::string windowTitle(HWND window);
Json windowList(HWND target);
void setVisibleBounds(HWND window, const RECT& bounds);
RECT visibleBounds(HWND window);

bool toggleTopmost(HWND window);
bool sendToNextDisplay(HWND window);

int opacityOf(HWND window);
bool opacityChanged(HWND window);
void setOpacity(HWND window, int percent);
void resetOpacity(HWND window);

}
