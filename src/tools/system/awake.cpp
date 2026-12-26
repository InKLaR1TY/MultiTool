#include "web/module.h"

#include "shared/ipc.h"

namespace mt::system {

void addAwake(web::Module& module) {
    module.operations["system.awake.run"] = [](const Json&, web::Call&) -> Json {
        if (const auto reply = pipeRequest("run_action", Json::Object{{"action", "system.awake"}}); !reply.ok) throw web::ToolError("tools.awake.failed", reply.error);
        return Json::Object{};
    };
}

}
