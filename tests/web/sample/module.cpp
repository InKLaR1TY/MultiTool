#include "web/module.h"

#include <chrono>
#include <thread>

namespace mt::sample {
namespace {

using namespace std::chrono_literals;

Json steps(const Json& input, web::Call& call) {
    for (std::int64_t i = 1; i <= input["count"].asInt(); ++i) call.progress(Json::Object{{"done", i}});
    return Json::Object{{"done", input["count"].asInt()}};
}

Json wait(const Json&, web::Call& call) {
    call.progress(Json::Object{{"started", true}});
    while (!call.stop.stop_requested()) std::this_thread::sleep_for(1ms);
    throw web::ToolError("sample.stopped");
}

}

web::Module module() {
    web::Module module;
    module.operations["sample.echo"] = [](const Json& input, web::Call&) { return input; };
    module.operations["sample.refuse"] = [](const Json&, web::Call&) -> Json { throw web::ToolError("sample.error", "подробность"); };
    module.operations["sample.crash"] = [](const Json&, web::Call&) -> Json { throw std::runtime_error("boom"); };
    module.operations["sample.odd"] = [](const Json&, web::Call&) -> Json { throw 5; };
    module.operations["sample.windows"] = [](const Json&, web::Call& call) {
        return Json(Json::Object{{"owner", reinterpret_cast<std::int64_t>(call.window)}, {"target", reinterpret_cast<std::int64_t>(call.target)}});
    };
    module.operations["sample.steps"] = steps;
    module.operations["sample.wait"] = wait;
    return module;
}

}
