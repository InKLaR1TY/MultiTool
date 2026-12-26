#pragma once

#include <string>
#include <string_view>

namespace mt {

bool logEvent(std::string_view eventKey, unsigned long code, std::string* error = nullptr);

}
