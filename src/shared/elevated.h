#pragma once

#include "json.h"
#include "win_handle.h"

#include <functional>
#include <string>
#include <string_view>

namespace mt {

using ElevatedLaunch = std::function<WinHandle(const std::wstring& channel, std::string& errorKey)>;

Json elevatedExchange(const Json& request, const ElevatedLaunch& launch, std::string& errorKey);
ElevatedLaunch elevatedTools(HWND owner);

bool processElevated();
bool elevatedChannel(std::wstring_view text);
bool serveElevated(std::wstring_view channel, const std::function<Json(const Json& request)>& work);

}
