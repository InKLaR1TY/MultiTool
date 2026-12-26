#include "web/module.h"

namespace mt::automation {

#define MT_TOOL(name) void name(web::Module& module);
#include "tools.inc"
#undef MT_TOOL

web::Module module() {
    web::Module module;
#define MT_TOOL(name) name(module);
#include "tools.inc"
#undef MT_TOOL
    return module;
}

}
