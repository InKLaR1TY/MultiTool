#pragma once

#include "store.h"

#include <functional>
#include <optional>
#include <stop_token>

namespace mt::helpers {

std::optional<Json> parseRates(std::string_view xml);
std::function<std::string(std::stop_token stop)>& ratesSource();

}
