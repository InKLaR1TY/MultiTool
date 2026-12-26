#pragma once

#include "test.h"
#include "shared/paths.h"
#include "tools/helpers/alarms.h"

namespace mt::helpers { web::Module module(); }

namespace mt::test {

inline Json call(std::string_view name, const Json& input = Json::Object{}) {
    static const auto module = helpers::module();
    web::Call context;
    return module.operations.find(name)->second(input, context);
}

inline std::string refusal(std::string_view name, const Json& input = Json::Object{}) {
    try { call(name, input); } catch (const web::ToolError& error) { return error.key; }
    return {};
}

void clean();

}
