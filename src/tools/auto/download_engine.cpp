#include "web/module.h"

#include "setup/engine_access.h"
#include "shared/paths.h"

namespace mt::automation {
namespace {

const EngineInfo& requested(const Json& input) {
    const auto catalog = loadModules(assetsDir());
    const auto id = input["id"].isNull() ? std::string("yt-dlp") : input["id"].asString();
    const auto* info = catalog ? setup::optionalEngine(id, *catalog) : nullptr;
    if (!info) throw web::ToolError("error.engine");
    return *info;
}

}

void addDownloadEngines(web::Module& module) {
    module.operations["media.download.engine_state"] = [](const Json& input, web::Call&) {
        return setup::optionalEngineState(requested(input));
    };
    module.operations["media.download.engine_fetch"] = [](const Json& input, web::Call& call) {
        const auto& info = requested(input);
        const auto result = setup::changeOptionalEngine(info.id, false, call.stop, call.progress);
        web::stopIfAsked(call);
        if (!result["ok"].asBool()) throw web::ToolError(result["error"].asString());
        return setup::optionalEngineState(info);
    };
}

}
