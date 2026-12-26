#pragma once

#include "shared/actions.h"

#include <span>

namespace mt::converters {

inline constexpr int backgroundSide = 320;
using BackgroundModel = std::function<std::vector<float>(std::span<const float> rgb)>;

BackgroundModel windowsBackgroundModel(std::filesystem::path path);
ActionResult removeBackground(const ActionContext& context, const Json& params, BackgroundModel model = {});

}
