#pragma once

#include <d2d1.h>

#include <string_view>

namespace mt {

bool parseIconPath(std::string_view data, ID2D1GeometrySink& sink);

}

