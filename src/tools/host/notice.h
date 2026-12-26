#pragma once

#include "shared/ipc.h"
#include "web/module_host.h"

#include <functional>

namespace mt::tools {

Json noticeFor(std::string_view action, const web::Outcome& outcome);

using AlarmCall = std::function<web::Outcome(const Json& input)>;
using CoreCall = std::function<PipeReply(std::string_view type, const Json& payload)>;

enum class Delivery { Done, Waiting, Failed };

Delivery deliverAlarms(const AlarmCall& alarm, const CoreCall& core);

}
