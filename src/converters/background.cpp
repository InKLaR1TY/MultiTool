#include "background_parts.h"
#include "parts.h"

#include <algorithm>
#include <cmath>
#include <new>

namespace mt::converters {
namespace {

using namespace background;

struct Apartment {
    HRESULT result = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    ~Apartment() { if (SUCCEEDED(result)) CoUninitialize(); }
};

void stage(const ActionContext& context, double fraction) {
    if (context.progress) context.progress({fraction, {}, {}});
    stopIfAsked(context.stop);
}

bool normalize(std::vector<float>& mask) {
    if (mask.size() != backgroundSide * backgroundSide ||
        !std::ranges::all_of(mask, [](float value) { return std::isfinite(value); }))
        throw Failure{"error.convert.background_model"};
    const auto [low, high] = std::ranges::minmax(mask);
    if (high < 0.05f) return false;
    if (high - low < 0.00001f) {
        if (low < 0.5f) return false;
        std::ranges::fill(mask, 1.0f);
    } else {
        for (auto& pixel : mask) pixel = (pixel - low) / (high - low);
    }
    return true;
}

ActionResult emptyMask() {
    auto result = toolDone({});
    result.notices.push_back({"notice.convert.background_empty", {}});
    return result;
}

}

ActionResult removeBackground(const ActionContext& context, const Json& params, BackgroundModel model) {
    const auto fill = params["fill"].isNull() ? std::string_view("none") : std::string_view(params["fill"].asString());
    if (context.files.size() != 1 || (fill != "none" && fill != "white" && fill != "black"))
        return toolFailed("error.action.params");
    try {
        stage(context, 0);
        const Apartment apartment;
        if (FAILED(apartment.result) && apartment.result != RPC_E_CHANGED_MODE) return toolFailed("error.convert.picture");
        ComPtr<IWICImagingFactory> factory;
        if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory))))
            return toolFailed("error.convert.picture");
        auto image = read(factory.Get(), extendedPath(Path(context.files.front())), context.stop);
        stage(context, 0.2);
        if (!model) model = windowsBackgroundModel(engine("u2netp"));
        auto rgb = modelInput(image, context.stop);
        stage(context, 0.35);
        auto mask = model(rgb);
        stage(context, 0.55);
        if (!normalize(mask) || !refine(image, mask, fill, context.stop)) return emptyMask();
        stage(context, 0.85);
        const auto wanted = beside(context, suffix("background"), L".png");
        if (wanted.empty()) return toolFailed("error.convert.output");
        const WorkFolder folder(wanted.parent_path());
        if (folder.path().empty()) return toolFailed("error.convert.output");
        const auto staged = folder.path() / L"result.png";
        write(factory.Get(), staged, image, context.stop);
        stage(context, 1);
        auto output = moveTo(staged, wanted);
        if (output.empty()) return toolFailed("error.convert.output");
        return toolDone({std::move(output)});
    } catch (const Failure& failure) {
        if (!failure.key.empty()) return toolFailed(failure.key, failure.detail);
        ActionResult result;
        result.cancelled = true;
        return result;
    } catch (const std::bad_alloc&) {
        return toolFailed("error.convert.background_memory");
    }
}

}
