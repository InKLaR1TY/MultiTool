#pragma once

#include "automation/automation.h"

namespace mt::converters {

ActionResult runFileChain(const Chain& chain, const ActionRegistry& registry, const ActionContext& context);
void registerUserFileActions(ActionRegistry& registry);

}
