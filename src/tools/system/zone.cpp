#include "place.h"
#include "target.h"

#include <cstdlib>

namespace mt::system {
namespace {

constexpr LONG farthest = 200000;

Json written(const RECT& area) { return Json::Object{{"left", area.left}, {"top", area.top}, {"right", area.right}, {"bottom", area.bottom}}; }

int whole(const Json& input, std::string_view name, int low, int high) {
    const auto value = input[name].asInt(low - 1LL);
    if (value < low || value > high) throw web::ToolError("tools.error.input");
    return static_cast<int>(value);
}

Json state(HWND target) {
    const auto all = displays();
    const auto current = target ? displayOf(all, target) : 0;
    Json::Array items;
    for (std::size_t i = 0; i < all.size(); ++i)
        items.emplace_back(Json::Object{{"width", all[i].area.right - all[i].area.left}, {"height", all[i].area.bottom - all[i].area.top},
            {"primary", all[i].primary}, {"current", i == current}});
    return items;
}

Json apply(const Json& input, web::Call&) {
    const auto window = chosenWindow(input);
    const auto all = displays();
    const auto display = whole(input, "display", 0, 63);
    const Cells cells{whole(input, "columns", 1, 24), whole(input, "rows", 1, 24), whole(input, "column", 0, 23), whole(input, "row", 0, 23),
        whole(input, "column_span", 1, 24), whole(input, "row_span", 1, 24)};
    if (!cells.valid()) throw web::ToolError("tools.error.input");
    if (static_cast<std::size_t>(display) >= all.size()) throw web::ToolError("zone.display_gone");
    const auto& target = all[static_cast<std::size_t>(display)];
    requireControl(window);
    const bool minimized = IsIconic(window);
    if (minimized) ShowWindow(window, SW_RESTORE);
    const bool maximized = IsZoomed(window);
    if (maximized) ShowWindow(window, SW_RESTORE);
    const auto before = visibleBounds(window);
    auto wanted = zone(target.work, cells, MulDiv(whole(input, "gap", 0, 64), static_cast<int>(target.dpi), 96));
    const bool resizable = (GetWindowLongPtrW(window, GWL_STYLE) & WS_THICKFRAME) != 0;
    if (!resizable) wanted = centred(wanted, {before.right - before.left, before.bottom - before.top});
    setVisibleBounds(window, wanted);
    const auto after = visibleBounds(window);
    const bool exact = std::abs((after.right - after.left) - (wanted.right - wanted.left)) <= 2 && std::abs((after.bottom - after.top) - (wanted.bottom - wanted.top)) <= 2;
    auto old = written(before);
    old["maximized"] = maximized;
    old["minimized"] = minimized;
    return Json::Object{{"before", std::move(old)}, {"fits", resizable && exact}};
}

Json restore(const Json& input, web::Call&) {
    const auto window = chosenWindow(input);
    const auto& old = input["before"];
    const RECT area{whole(old, "left", -farthest, farthest), whole(old, "top", -farthest, farthest), whole(old, "right", -farthest, farthest), whole(old, "bottom", -farthest, farthest)};
    if (IsRectEmpty(&area)) throw web::ToolError("tools.error.input");
    requireControl(window);
    if (IsIconic(window)) ShowWindow(window, SW_RESTORE);
    if (IsZoomed(window)) ShowWindow(window, SW_RESTORE);
    setVisibleBounds(window, area);
    if (old["maximized"].asBool()) ShowWindow(window, SW_MAXIMIZE);
    if (old["minimized"].asBool()) ShowWindow(window, SW_SHOWMINNOACTIVE);
    return Json::Object{};
}

}

void addZone(web::Module& module) {
    auto& operations = module.operations;
    operations["window.zone.windows"] = [](const Json&, web::Call& call) {
        auto result = windowList(call.target);
        result["displays"] = state(call.target);
        return result;
    };
    operations["window.zone.apply"] = apply;
    operations["window.zone.restore"] = restore;
}

}
