#include "target.h"

#include <cmath>

namespace mt::system {
namespace {

constexpr wchar_t property[] = L"MultiTool.Opacity";
constexpr UINT_PTR marker = 0x10000, wasLayered = 0x20000;
constexpr int lowest = 20;

struct Layer {
    COLORREF key = 0;
    BYTE alpha = 255;
    DWORD flags = 0;
    bool layered = false, known = true;
};

Layer read(HWND window) {
    Layer layer;
    layer.layered = (GetWindowLongPtrW(window, GWL_EXSTYLE) & WS_EX_LAYERED) != 0;
    if (layer.layered) layer.known = GetLayeredWindowAttributes(window, &layer.key, &layer.alpha, &layer.flags) != 0;
    if (!(layer.flags & LWA_ALPHA)) layer.alpha = 255;
    return layer;
}

UINT_PTR original(HWND window) { return reinterpret_cast<UINT_PTR>(GetPropW(window, property)); }

void setStyle(HWND window, bool layered) {
    const auto style = GetWindowLongPtrW(window, GWL_EXSTYLE);
    SetLastError(ERROR_SUCCESS);
    if (!SetWindowLongPtrW(window, GWL_EXSTYLE, layered ? style | WS_EX_LAYERED : style & ~static_cast<LONG_PTR>(WS_EX_LAYERED)) && GetLastError()) failWindows("tools.error.failed");
}

Json describe(HWND window) {
    return Json::Object{{"title", windowTitle(window)}, {"opacity", opacityOf(window)}, {"changed", opacityChanged(window)}};
}

}

int opacityOf(HWND window) { return static_cast<int>(std::lround(read(window).alpha * 100 / 255.0)); }

bool opacityChanged(HWND window) { return original(window) != 0; }

void setOpacity(HWND window, int percent) {
    if (percent < lowest || percent > 100) throw web::ToolError("tools.error.input");
    requireControl(window);
    const auto layer = read(window);
    if (!layer.known && !original(window)) throw web::ToolError("opacity.own_layer");
    if (!original(window)) {
        const auto value = marker | (layer.layered ? wasLayered : 0) | (static_cast<UINT_PTR>(layer.flags & 0xFF) << 8) | layer.alpha;
        if (!SetPropW(window, property, reinterpret_cast<HANDLE>(value))) failWindows("tools.error.failed");
    }
    if (!layer.layered) setStyle(window, true);
    if (!SetLayeredWindowAttributes(window, layer.key, static_cast<BYTE>(std::lround(percent * 255 / 100.0)), layer.flags | LWA_ALPHA)) failWindows("tools.error.failed");
}

void resetOpacity(HWND window) {
    const auto before = original(window);
    if (!before) return;
    requireControl(window);
    if (before & wasLayered) {
        if (!SetLayeredWindowAttributes(window, read(window).key, static_cast<BYTE>(before & 0xFF), static_cast<DWORD>(before >> 8 & 0xFF))) failWindows("tools.error.failed");
    } else {
        setStyle(window, false);
        RedrawWindow(window, nullptr, nullptr, RDW_ERASE | RDW_INVALIDATE | RDW_FRAME | RDW_ALLCHILDREN);
    }
    RemovePropW(window, property);
}

void addOpacity(web::Module& module) {
    auto& operations = module.operations;
    operations["window.opacity.windows"] = [](const Json&, web::Call& call) { return windowList(call.target); };
    operations["window.opacity.state"] = [](const Json& input, web::Call&) { return describe(chosenWindow(input)); };
    operations["window.opacity.set"] = [](const Json& input, web::Call&) {
        const auto window = chosenWindow(input);
        setOpacity(window, static_cast<int>(input["opacity"].asInt()));
        return describe(window);
    };
    operations["window.opacity.reset"] = [](const Json& input, web::Call&) {
        const auto window = chosenWindow(input);
        resetOpacity(window);
        return describe(window);
    };
}

}
