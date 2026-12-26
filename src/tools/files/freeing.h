#pragma once

#include "common.h"

namespace mt::files {

struct FreeingLimits {
    DWORD closing = 10000, ending = 3000, recycling = 3000, life = 120000;
};
FreeingLimits& freeingLimits();
Json planFreeing(const Json& input, web::Call& call);
Json freeAndRecycle(const Json& input, web::Call& call);

}
