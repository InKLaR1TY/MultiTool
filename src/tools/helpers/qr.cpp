#include "store.h"

#include "screen/image.h"

#include <combaseapi.h>

#include <algorithm>

namespace mt::helpers {
namespace {

struct Apartment {
    HRESULT state = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    ~Apartment() { if (SUCCEEDED(state)) CoUninitialize(); }
};

std::uint32_t colour(const Json& value) {
    const auto& text = value.asString();
    if (text.size() != 7 || text[0] != '#' || text.find_first_not_of("0123456789abcdefABCDEF", 1) != std::string::npos) throw web::ToolError("tools.error.input");
    return 0xFF000000 | static_cast<std::uint32_t>(std::stoul(text.substr(1), nullptr, 16));
}

screen::Image picture(const Json& input) {
    if (!input["rows"].isArray()) throw web::ToolError("tools.error.input");
    const auto& rows = input["rows"].asArray();
    const auto count = static_cast<int>(rows.size());
    const auto margin = input["margin"].asInt(-1), side = input["size"].asInt();
    if (count < 21 || count > 177 || margin < 0 || margin > 20 || side < count + margin * 2 || side > 4096) throw web::ToolError("tools.error.input");
    if (!std::ranges::all_of(rows, [&](const Json& row) { return row.asString().size() == rows.size(); })) throw web::ToolError("tools.error.input");
    const auto dark = colour(input["dark"]), light = colour(input["light"]);
    const auto size = static_cast<int>(side), scale = size / (count + static_cast<int>(margin) * 2), start = (size - scale * count) / 2;
    screen::Image image(size, size, light);
    for (int y = 0; y < count * scale; ++y) {
        const auto& row = rows[static_cast<std::size_t>(y / scale)].asString();
        for (int x = 0; x < count * scale; ++x)
            if (row[static_cast<std::size_t>(x / scale)] == '1') image.at(start + x, start + y) = dark;
    }
    return image;
}

Json save(const Json& input, web::Call&) {
    const Apartment apartment;
    const auto file = chosenPath(input);
    if (std::string error; !screen::save(picture(input), file, &error)) throw web::ToolError("tools.error.io", error);
    return Json::Object{};
}

Json saveText(const Json& input, web::Call&) {
    const auto& text = textField(input, "svg", 4 * 1024 * 1024);
    if (!text.starts_with("<svg ")) throw web::ToolError("tools.error.input");
    writeFile(chosenPath(input), text);
    return Json::Object{};
}

Json copy(const Json& input, web::Call& call) {
    const Apartment apartment;
    if (!screen::copyToClipboard(call.window, picture(input))) throw web::ToolError("tools.error.clipboard");
    return Json::Object{};
}

}

void addQr(web::Module& module) {
    module.operations["help.qr.save"] = save;
    module.operations["help.qr.save_svg"] = saveText;
    module.operations["help.qr.copy_image"] = copy;
}

}
