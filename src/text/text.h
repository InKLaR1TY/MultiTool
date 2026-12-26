#pragma once

#include "shared/actions.h"

namespace mt {

struct QuickAnswer {
    std::string expression;
    std::string value;
    std::string unitKey;
    std::string errorKey;
};

void registerTextActions(ActionRegistry& registry);
std::optional<QuickAnswer> quickAnswer(std::string_view query);
std::string fixLayout(std::string_view text);

}
