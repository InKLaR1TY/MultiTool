#pragma once

#include "json.h"

#include <windows.h>

#include <string>
#include <vector>

namespace mt::tools {

std::vector<std::wstring> chooseFiles(HWND owner, const Json& options, bool save);
bool showFile(const std::wstring& path);
bool copyText(HWND owner, std::string_view text, bool secret = false);

}
