#pragma once

#include <windows.h>

#include <cstddef>
#include <cstdint>

extern "C" {

struct MtModuleCall {
    void* context;
    HWND window;
    HWND target;
    void (*progress)(void* context, const char* json, std::size_t size);
    void (*finish)(void* context, const char* json, std::size_t size);
    void (*fail)(void* context, const char* json, std::size_t size);
    void (*cancellation)(void* context, void* target, void (*stop)(void* target));
};

struct MtModule {
    std::uint32_t version;
    int (*has)(const char* name, std::size_t size);
    int (*call)(const char* name, std::size_t nameSize, const char* input, std::size_t inputSize, const MtModuleCall* call);
};

using MtModuleEntry = const MtModule* (*)();

}

namespace mt::web {

inline constexpr std::uint32_t moduleVersion = 1;
inline constexpr char moduleEntry[] = "mtModule";

}
