#include "converters/background.h"
#include "converters/converters.h"
#include "convert/tools.h"
#include "documents/support.h"
#include "engines/engines.h"
#include "shared/paths.h"

#include <psapi.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <fstream>
#include <iostream>

namespace {

using documents_test::Folder;
using Microsoft::WRL::ComPtr;
using Path = std::filesystem::path;
using Pixel = std::array<BYTE, 4>;
using mt::converters::backgroundSide;
using mt::converters::removeBackground;
using mt::converters::windowsBackgroundModel;
constexpr int side = backgroundSide, plane = side * side;

class Wic {
public:
    Wic() {
        const auto apartment = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        MT_CHECK(SUCCEEDED(apartment));
        const auto created = CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory));
        if (FAILED(created)) CoUninitialize();
        MT_CHECK(SUCCEEDED(created));
    }
    ~Wic() {
        factory.Reset();
        CoUninitialize();
    }

    ComPtr<IWICImagingFactory> factory;
};

void fixture(const Wic& wic, const Path& file, UINT width, UINT height, const std::function<Pixel(UINT, UINT)>& pixel,
    IWICColorContext* profile = nullptr, unsigned orientation = 0) {
    ComPtr<IWICStream> stream;
    MT_CHECK(SUCCEEDED(wic.factory->CreateStream(&stream)));
    MT_CHECK(SUCCEEDED(stream->InitializeFromFilename(file.c_str(), GENERIC_WRITE)));
    ComPtr<IWICBitmapEncoder> encoder;
    MT_CHECK(SUCCEEDED(wic.factory->CreateEncoder(orientation ? GUID_ContainerFormatJpeg : GUID_ContainerFormatPng, nullptr, &encoder)));
    MT_CHECK(SUCCEEDED(encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache)));
    ComPtr<IWICBitmapFrameEncode> frame;
    ComPtr<IPropertyBag2> options;
    MT_CHECK(SUCCEEDED(encoder->CreateNewFrame(&frame, &options)));
    MT_CHECK(SUCCEEDED(frame->Initialize(options.Get())));
    MT_CHECK(SUCCEEDED(frame->SetSize(width, height)));
    MT_CHECK(SUCCEEDED(frame->SetResolution(120, 240)));
    GUID format = orientation ? GUID_WICPixelFormat24bppBGR : GUID_WICPixelFormat32bppBGRA;
    const GUID expected = format;
    MT_CHECK(SUCCEEDED(frame->SetPixelFormat(&format)));
    MT_CHECK(format == expected);
    if (profile) MT_CHECK(SUCCEEDED(frame->SetColorContexts(1, &profile)));
    if (orientation) {
        ComPtr<IWICMetadataQueryWriter> tags;
        MT_CHECK(SUCCEEDED(frame->GetMetadataQueryWriter(&tags)));
        PROPVARIANT value{};
        value.vt = VT_UI2;
        value.uiVal = static_cast<USHORT>(orientation);
        MT_CHECK(SUCCEEDED(tags->SetMetadataByName(L"/app1/ifd/{ushort=274}", &value)));
    }
    const UINT channels = orientation ? 3 : 4;
    const UINT stride = width * channels;
    std::vector<BYTE> bytes(stride);
    for (UINT y = 0; y < height; ++y) {
        for (UINT x = 0; x < width; ++x) {
            const auto value = pixel(x, y);
            std::copy_n(value.data(), channels, bytes.data() + x * channels);
        }
        MT_CHECK(SUCCEEDED(frame->WritePixels(1, stride, stride, bytes.data())));
    }
    MT_CHECK(SUCCEEDED(frame->Commit()));
    MT_CHECK(SUCCEEDED(encoder->Commit()));
}

struct Reading {
    UINT width = 0, height = 0;
    double dpiX = 0, dpiY = 0;
    std::vector<Pixel> pixels;
    std::vector<BYTE> profile;

    Pixel at(UINT x, UINT y) const { return pixels.at(std::size_t(y) * width + x); }
};

Reading inspect(const Wic& wic, const Path& file) {
    Reading result;
    ComPtr<IWICBitmapDecoder> decoder;
    MT_CHECK(SUCCEEDED(wic.factory->CreateDecoderFromFilename(file.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &decoder)));
    ComPtr<IWICBitmapFrameDecode> frame;
    MT_CHECK(SUCCEEDED(decoder->GetFrame(0, &frame)));
    MT_CHECK(SUCCEEDED(frame->GetSize(&result.width, &result.height)));
    MT_CHECK(SUCCEEDED(frame->GetResolution(&result.dpiX, &result.dpiY)));
    ComPtr<IWICFormatConverter> converter;
    MT_CHECK(SUCCEEDED(wic.factory->CreateFormatConverter(&converter)));
    MT_CHECK(SUCCEEDED(converter->Initialize(frame.Get(), GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom)));
    result.pixels.resize(std::size_t(result.width) * result.height);
    MT_CHECK(SUCCEEDED(converter->CopyPixels(nullptr, result.width * 4, static_cast<UINT>(result.pixels.size() * 4),
        reinterpret_cast<BYTE*>(result.pixels.data()))));
    UINT count = 0;
    if (SUCCEEDED(frame->GetColorContexts(0, nullptr, &count)) && count == 1) {
        ComPtr<IWICColorContext> context;
        MT_CHECK(SUCCEEDED(wic.factory->CreateColorContext(&context)));
        auto* raw = context.Get();
        MT_CHECK(SUCCEEDED(frame->GetColorContexts(1, &raw, &count)));
        UINT size = 0;
        if (SUCCEEDED(context->GetProfileBytes(0, nullptr, &size))) {
            result.profile.resize(size);
            MT_CHECK(SUCCEEDED(context->GetProfileBytes(size, result.profile.data(), &size)));
        }
    }
    return result;
}

mt::ActionContext request(const Path& input) {
    mt::ActionContext context;
    context.kind = mt::ContextKind::Files;
    context.files = {input.native()};
    return context;
}

constexpr auto solid = [](UINT, UINT) -> Pixel { return {41, 83, 129, 255}; };
constexpr auto full = [](std::span<const float>) { return std::vector<float>(plane, 1); };

float opacity(double x) {
    return static_cast<float>(std::clamp(std::min(x - 0.25, 0.75 - x) / 0.03 + 0.5, 0.0, 1.0));
}

std::vector<float> object(std::span<const float>) {
    std::vector<float> mask(plane);
    for (int y = 0; y < side; ++y)
        for (int x = 0; x < side; ++x)
            mask[y * side + x] = opacity((x + 0.5) / side);
    return mask;
}

std::string varint(std::uint64_t value) {
    std::string result;
    while (value >= 128) {
        result += static_cast<char>((value & 127) | 128);
        value >>= 7;
    }
    result += static_cast<char>(value);
    return result;
}

std::string number(unsigned field, std::uint64_t value) {
    return varint(field << 3) + varint(value);
}

std::string bytes(unsigned field, std::string_view value) {
    return varint((field << 3) | 2) + varint(value.size()) + std::string(value);
}

std::string valueInfo(std::string_view name, unsigned channels) {
    std::string shape;
    for (const auto dimension : {1U, channels, unsigned(side), unsigned(side)}) shape += bytes(1, number(1, dimension));
    return bytes(1, name) + bytes(2, bytes(1, number(1, 1) + bytes(2, shape)));
}

std::string tinyModel() {
    const auto axes = bytes(1, "axes") + number(8, 1) + number(20, 7);
    const auto node = bytes(1, "rgb") + bytes(2, "mask") + bytes(4, "ReduceMean") + bytes(5, axes);
    const auto graph = bytes(1, node) + bytes(2, "background-test") + bytes(11, valueInfo("rgb", 3)) + bytes(12, valueInfo("mask", 1));
    return number(1, 6) + bytes(7, graph) + bytes(8, number(2, 11));
}

void binary(const Path& file, std::string_view contents) {
    std::ofstream stream(file, std::ios::binary);
    stream.write(contents.data(), static_cast<std::streamsize>(contents.size()));
    MT_CHECK(stream.good());
}

class IsolatedData {
public:
    explicit IsolatedData(const Path& place) : previous_(mt::dataDir()) {
        MT_CHECK(mt::ownDataPlace());
        std::filesystem::create_directory(place);
        MT_CHECK(SetEnvironmentVariableW(L"MULTITOOL_DATA_DIR", place.c_str()));
    }
    ~IsolatedData() { SetEnvironmentVariableW(L"MULTITOOL_DATA_DIR", previous_.c_str()); }

private:
    Path previous_;
};

Path packFile(std::string_view id) {
    const auto* info = mt::findEngineInfo(id);
    MT_CHECK(info && !info->file.empty());
    const auto folder = mt::enginePackFolder(*info, mt::enginePackRoot());
    std::filesystem::create_directories(folder);
    return folder / info->file;
}

}

MT_TEST(background_soft_edges_straight_alpha_and_fills) {
    const Wic wic;
    const Folder folder;
    const auto input = folder / L"subject.png";
    constexpr UINT width = 640, height = 96;
    fixture(wic, input, width, height, [](UINT x, UINT y) -> Pixel {
        const float alpha = opacity((x + 0.5) / width);
        return {static_cast<BYTE>(std::lerp(240.0f, 20.0f, alpha)), 60,
            static_cast<BYTE>(std::lerp(15.0f, 230.0f, alpha)), y < 10 ? BYTE{100} : BYTE{255}};
    });
    const auto original = inspect(wic, input);
    const auto run = [&](std::string_view fill) {
        auto result = removeBackground(request(input), mt::Json::Object{{"fill", std::string(fill)}}, object);
        if (!result.ok) std::cerr << result.errorKey << ' ' << result.errorDetail << '\n';
        MT_CHECK(result.ok && result.outputs.size() == 1 && result.outputs.front() != input);
        return result.outputs.front();
    };
    const auto clear = run("none");
    const auto white = run("white");
    const auto black = run("black");
    MT_CHECK(clear != white && white != black && clear != black);
    const auto transparent = inspect(wic, clear);
    const auto sheet = inspect(wic, white), dark = inspect(wic, black);
    MT_EQ(transparent.at(20, 48)[3], 0);
    MT_EQ(transparent.at(320, 48), (Pixel{20, 60, 230, 255}));
    MT_EQ(transparent.at(320, 3), (Pixel{20, 60, 230, 100}));
    MT_EQ(sheet.at(20, 48), (Pixel{255, 255, 255, 255}));
    MT_EQ(dark.at(20, 48), (Pixel{0, 0, 0, 255}));
    MT_EQ(inspect(wic, input).pixels, original.pixels);
    MT_CHECK(std::abs(transparent.dpiX - 120) < 0.1 && std::abs(transparent.dpiY - 240) < 0.1);
    unsigned soft = 0, despilled = 0;
    for (UINT x = 140; x < 180; ++x) {
        const auto pixel = transparent.at(x, 48);
        if (pixel[3] > 25 && pixel[3] < 230) {
            ++soft;
            if (pixel[0] + 10 < original.at(x, 48)[0]) ++despilled;
            MT_CHECK(sheet.at(x, 48)[0] > dark.at(x, 48)[0]);
        }
    }
    MT_CHECK(soft >= 3 && despilled >= 2);
}

MT_TEST(background_orientation_profile_and_narrow_pictures) {
    const Wic wic;
    const Folder folder;
    const auto photo = folder / L"turned.jpg";
    fixture(wic, photo, 40, 16, [](UINT x, UINT) -> Pixel { return x < 20 ? Pixel{5, 5, 250, 255} : Pixel{250, 5, 5, 255}; }, nullptr, 6);
    const auto rotated = removeBackground(request(photo), {}, [&](std::span<const float> rgb) {
        MT_CHECK(rgb[3 * (30 * side + 160)] > 220);
        MT_CHECK(rgb[3 * (280 * side + 160) + 2] > 220);
        return full(rgb);
    });
    MT_CHECK(rotated.ok && rotated.outputs.size() == 1);
    const auto oriented = inspect(wic, rotated.outputs.front());
    MT_EQ(oriented.width, 16U);
    MT_EQ(oriented.height, 40U);
    MT_CHECK(std::abs(oriented.dpiX - 240) < 0.1 && std::abs(oriented.dpiY - 120) < 0.1);

    std::array<wchar_t, MAX_PATH> windows{};
    MT_CHECK(GetWindowsDirectoryW(windows.data(), static_cast<UINT>(windows.size())) != 0);
    ComPtr<IWICColorContext> profile;
    MT_CHECK(SUCCEEDED(wic.factory->CreateColorContext(&profile)));
    MT_CHECK(SUCCEEDED(profile->InitializeFromFilename((Path(windows.data()) / L"System32/spool/drivers/color/sRGB Color Space Profile.icm").c_str())));
    const std::array sizes{std::pair{1U, 1U}, std::pair{1U, 1025U}, std::pair{1025U, 1U}};
    for (const auto& [width, height] : sizes) {
        const auto source = folder / (std::to_wstring(width) + L"x" + std::to_wstring(height) + L".png").c_str();
        fixture(wic, source, width, height, solid, profile.Get());
        const auto output = removeBackground(request(source), {}, full);
        if (!output.ok) std::cerr << output.errorKey << ' ' << output.errorDetail << '\n';
        MT_CHECK(output.ok && output.outputs.size() == 1);
        const auto decoded = inspect(wic, output.outputs.front());
        MT_EQ(decoded.width, width);
        MT_EQ(decoded.height, height);
        MT_EQ(decoded.at(0, 0), solid(0, 0));
        MT_CHECK(!decoded.profile.empty());
        MT_EQ(decoded.profile, inspect(wic, source).profile);
    }
}

MT_TEST(background_empty_limit_and_cancel_leave_no_output) {
    const Wic wic;
    const Folder folder;
    const auto input = folder / L"blank.png";
    fixture(wic, input, 16, 16, solid);
    auto context = request(input);
    const auto empty = removeBackground(context, {}, [](std::span<const float>) {
        auto mask = std::vector<float>(plane, 0.005f);
        mask[0] = 0.01f;
        return mask;
    });
    MT_CHECK(empty.ok && empty.outputs.empty());
    MT_EQ(empty.notices.at(0).key, "notice.convert.background_empty");
    for (const double point : {0.0, 0.35, 0.55, 0.85, 1.0}) {
        std::stop_source stop;
        context.stop = stop.get_token();
        context.progress = [&](const mt::ActionProgress& progress) {
            if (progress.fraction == point) stop.request_stop();
        };
        const auto cancelled = removeBackground(context, {}, full);
        MT_CHECK(cancelled.cancelled && cancelled.outputs.empty());
        MT_EQ(std::distance(std::filesystem::directory_iterator(folder / L"."), std::filesystem::directory_iterator{}), 1);
    }
    const auto big = folder / L"too-big.png";
    fixture(wic, big, 10001, 5000, solid);
    const auto refused = removeBackground(request(big), {}, [](std::span<const float> rgb) {
        MT_CHECK(false);
        return full(rgb);
    });
    MT_EQ(refused.errorKey, "error.convert.background_size");
    MT_CHECK(refused.outputs.empty());
}

MT_TEST(background_missing_damaged_and_real_windows_model) {
    const Wic wic;
    const Folder folder;
    const IsolatedData data(folder / L"data");
    const auto input = folder / L"model-source.png";
    fixture(wic, input, 320, 16, [](UINT x, UINT) -> Pixel { return x < 160 ? Pixel{0, 0, 0, 255} : Pixel{224, 224, 224, 255}; });
    const auto file = packFile("u2netp");
    const auto context = request(input);
    mt::ActionRegistry tools;
    mt::converters::install();
    mt::registerTools(tools);
    const auto run = [&] { return tools.run("image.background", context, {}); };
    MT_EQ(run().errorKey, "error.convert.engine_absent");
    const auto broken = folder / L"broken.onnx";
    binary(broken, "broken model");
    const auto damaged = removeBackground(context, {}, windowsBackgroundModel(broken));
    if (damaged.errorKey != "error.convert.background_model") std::cerr << damaged.errorKey << ' ' << damaged.errorDetail << '\n';
    MT_EQ(damaged.errorKey, "error.convert.background_model");
    binary(file, tinyModel());
    const auto model = windowsBackgroundModel(file);
    std::vector<float> rgb(3 * plane, 0);
    rgb[3] = 200;
    const auto mask = model(rgb);
    MT_EQ(mask.size(), std::size_t(plane));
    MT_CHECK(std::abs((mask.at(1) - mask.at(0)) - (1.0f / 0.229f / 3)) < 0.0001f);
    const auto result = run();
    if (!result.ok) std::cerr << result.errorKey << ' ' << result.errorDetail << '\n';
    MT_CHECK(result.ok && result.outputs.size() == 1);
    const auto photo = inspect(wic, result.outputs.front());
    MT_EQ(photo.at(20, 8)[3], 0);
    MT_EQ(photo.at(300, 8)[3], 255);
}

MT_TEST(background_falls_back_to_imagemagick_and_checks_dimensions_first) {
    const Wic wic;
    const Folder folder;
    const IsolatedData data(folder / L"data");
    const auto magick = packFile("imagemagick");
    std::filesystem::copy_file(mt::executableDir() / L"mt_test_background_magick.exe", magick);
    fixture(wic, magick.parent_path() / L"decoded.png", 32, 16, solid);
    const auto input = folder / L"fallback [1].tga";
    binary(input, std::string(17, '\0') + 'S');
    const auto converted = removeBackground(request(input), {}, full);
    if (!converted.ok) std::cerr << converted.errorKey << ' ' << converted.errorDetail << '\n';
    MT_CHECK(converted.ok && converted.outputs.size() == 1);
    const auto png = inspect(wic, converted.outputs.front());
    MT_EQ(png.width, 32U);
    MT_EQ(png.height, 16U);
    MT_EQ(png.at(0, 0), solid(0, 0));
    binary(input, std::string(17, '\0') + 'L');
    const auto refused = removeBackground(request(input), {}, full);
    MT_EQ(refused.errorKey, "error.convert.background_size");
    MT_CHECK(refused.outputs.empty());
}

MT_TEST(background_fake_model_large_picture_benchmarks) {
    const Wic wic;
    const Folder folder;
    const std::array sizes{std::pair{4000U, 3000U}, std::pair{10000U, 5000U}};
    for (const auto& [width, height] : sizes) {
        const auto source = folder / (std::to_wstring(width) + L".png").c_str();
        fixture(wic, source, width, height, [width](UINT x, UINT y) -> Pixel {
            const auto grain = static_cast<BYTE>((x ^ y) % 32);
            return x < width / 4 || x > width * 3 / 4 ? Pixel{220, 30, grain, 255} : Pixel{grain, 70, 220, 255};
        });
        const auto start = std::chrono::steady_clock::now();
        const auto result = removeBackground(request(source), {}, object);
        const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start);
        if (!result.ok) std::cerr << result.errorKey << ' ' << result.errorDetail << '\n';
        MT_CHECK(result.ok && result.outputs.size() == 1);
        PROCESS_MEMORY_COUNTERS memory{};
        memory.cb = sizeof(memory);
        MT_CHECK(GetProcessMemoryInfo(GetCurrentProcess(), &memory, sizeof(memory)));
        std::cout << "background benchmark " << width * height / 1'000'000 << " MP: " << elapsed.count()
            << " ms, peak working set " << memory.PeakWorkingSetSize / 1024 << " KiB, peak commit "
            << memory.PeakPagefileUsage / 1024 << " KiB\n";
        MT_CHECK(memory.PeakPagefileUsage < 1'500'000'000);
    }
}
