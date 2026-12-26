#pragma once

#include "common.h"

#include <functional>

namespace mt::system {

Json elevate(HWND owner, std::string_view operation, Json input);
void settle(const std::function<void()>& work, const std::function<bool()>& reached);
Json applyElevated(const Json& request);
void onlyFields(const Json& input, std::initializer_list<std::string_view> names);

}
