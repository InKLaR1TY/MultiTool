#include "web/module_abi.h"

extern "C" __declspec(dllexport) const MtModule* mtModule() {
    static const MtModule table{99, [](const char*, std::size_t) { return 1; }, nullptr};
    return &table;
}
