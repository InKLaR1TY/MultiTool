#pragma once

#include "module.h"
#include "module_abi.h"

namespace mt::web {

int hasOperation(const Module& module, const char* name, std::size_t size);
int callOperation(const Module& module, const char* name, std::size_t nameSize, const char* input, std::size_t inputSize, const MtModuleCall* call);

}

#define MT_EXPORT_MODULE(factory) \
    namespace { const ::mt::web::Module& exportedModule() { static const ::mt::web::Module module = factory(); return module; } } \
    extern "C" __declspec(dllexport) const MtModule* mtModule() { \
        try { exportedModule(); } catch (...) { return nullptr; } \
        static const MtModule table{::mt::web::moduleVersion, \
            [](const char* name, std::size_t size) { return ::mt::web::hasOperation(exportedModule(), name, size); }, \
            [](const char* name, std::size_t nameSize, const char* input, std::size_t inputSize, const MtModuleCall* call) { \
                return ::mt::web::callOperation(exportedModule(), name, nameSize, input, inputSize, call); }}; \
        return &table; \
    }
