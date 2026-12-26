#pragma once

#include "convert/tools.h"

namespace mt::converters {

ActionResult runSpeech(std::string_view id, const ActionContext& context, const Json& params);

}
