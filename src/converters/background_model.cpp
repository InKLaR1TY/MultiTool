#include "background_parts.h"

#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.AI.MachineLearning.h>

#include <algorithm>
#include <array>

namespace mt::converters {
namespace {

using namespace winrt::Windows::AI::MachineLearning;
using background::Failure;

constexpr int plane = backgroundSide * backgroundSide;
constexpr std::array<std::int64_t, 4> inputShape{1, 3, backgroundSide, backgroundSide};
constexpr std::array<std::int64_t, 4> maskShape{1, 1, backgroundSide, backgroundSide};

void requireShape(const ILearningModelFeatureDescriptor& feature, std::span<const std::int64_t> wanted) {
    const auto tensor = feature.try_as<TensorFeatureDescriptor>();
    if (!tensor || tensor.TensorKind() != TensorKind::Float ||
        !std::ranges::equal(tensor.Shape(), wanted)) throw Failure{"error.convert.background_model"};
}

std::vector<float> evaluate(const std::filesystem::path& path, std::span<const float> rgb) {
    std::error_code error;
    if (path.empty() || !std::filesystem::is_regular_file(path, error))
        throw Failure{"error.convert.engine_absent", "U2-Net small"};
    if (rgb.size() != 3 * plane) throw Failure{"error.convert.background_model"};

    try {
        winrt::get_activation_factory<LearningModel, ILearningModelStatics>();
    } catch (const winrt::hresult_error&) {
        throw Failure{"error.convert.background_runtime"};
    }

    try {
        const auto model = LearningModel::LoadFromFilePath(path.native());
        const auto inputs = model.InputFeatures();
        const auto outputs = model.OutputFeatures();
        if (inputs.Size() != 1 || outputs.Size() < 1) throw Failure{"error.convert.background_model"};
        const auto input = inputs.GetAt(0);
        const auto output = outputs.GetAt(0);
        requireShape(input, inputShape);
        requireShape(output, maskShape);

        constexpr float mean[]{0.485f, 0.456f, 0.406f};
        constexpr float deviation[]{0.229f, 0.224f, 0.225f};
        const float highest = *std::ranges::max_element(rgb);
        const float scale = highest > 0 ? 1.0f / highest : 0.0f;
        std::vector<float> normalized(rgb.size());
        for (int channel = 0; channel < 3; ++channel) {
            for (int i = 0; i < plane; ++i)
                normalized[channel * plane + i] = (rgb[3 * i + channel] * scale - mean[channel]) / deviation[channel];
        }
        const LearningModelSession session(model, LearningModelDevice(LearningModelDeviceKind::Cpu));
        const LearningModelBinding binding(session);
        binding.Bind(input.Name(), TensorFloat::CreateFromShapeArrayAndDataArray(inputShape, normalized));
        const auto result = session.Evaluate(binding, L"").Outputs().Lookup(output.Name()).as<TensorFloat>();
        const auto values = result.GetAsVectorView();
        if (values.Size() != plane) throw Failure{"error.convert.background_model"};
        std::vector<float> mask(plane);
        values.GetMany(0, mask);
        return mask;
    } catch (const winrt::hresult_error& error) {
        const auto key = error.code() == REGDB_E_CLASSNOTREG || error.code() == HRESULT_FROM_WIN32(ERROR_MOD_NOT_FOUND)
            ? "error.convert.background_runtime" : "error.convert.background_model";
        throw Failure{key, std::to_string(static_cast<std::uint32_t>(error.code().value))};
    }
}

}

BackgroundModel windowsBackgroundModel(std::filesystem::path path) {
    return [path = std::move(path)](std::span<const float> rgb) { return evaluate(path, rgb); };
}

}
