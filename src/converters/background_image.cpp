#include "background_parts.h"
#include "parts.h"

#include "engines/engine_run.h"

#include <algorithm>
#include <charconv>

namespace mt::converters::background {
namespace {

void require(HRESULT result, std::string_view key = "error.convert.picture") {
    if (FAILED(result)) throw Failure{key, std::to_string(static_cast<std::uint32_t>(result))};
}

void checkSize(UINT width, UINT height) {
    if (!width || !height) throw Failure{"error.convert.picture"};
    if (std::uint64_t(width) * height > maxPixels) throw Failure{"error.convert.background_size"};
}

unsigned orientation(IWICBitmapFrameDecode* frame) {
    ComPtr<IWICMetadataQueryReader> reader;
    if (FAILED(frame->GetMetadataQueryReader(&reader))) return 1;
    for (const auto* name : {L"System.Photo.Orientation", L"/app1/ifd/{ushort=274}", L"/ifd/{ushort=274}", L"/eXIf/ifd/{ushort=274}"}) {
        PROPVARIANT value{};
        const auto result = reader->GetMetadataByName(name, &value);
        const auto number = value.vt == VT_UI2 ? value.uiVal : value.vt == VT_UI4 ? value.ulVal : 0;
        PropVariantClear(&value);
        if (SUCCEEDED(result) && number >= 1 && number <= 8) return number;
    }
    return 1;
}

ComPtr<IWICColorContext> profileOf(IWICImagingFactory* factory, IWICBitmapFrameDecode* frame) {
    UINT count = 0;
    if (FAILED(frame->GetColorContexts(0, nullptr, &count)) || !count) return {};
    std::vector<ComPtr<IWICColorContext>> contexts(count);
    std::vector<IWICColorContext*> raw;
    for (auto& context : contexts) {
        require(factory->CreateColorContext(&context));
        raw.push_back(context.Get());
    }
    if (FAILED(frame->GetColorContexts(count, raw.data(), &count))) return {};
    for (auto& context : contexts) {
        WICColorContextType type{};
        if (SUCCEEDED(context->GetType(&type)) && type == WICColorContextProfile) return context;
    }
    return {};
}

bool rgbProfile(IWICColorContext* profile) {
    UINT size = 0;
    require(profile->GetProfileBytes(0, nullptr, &size));
    std::vector<BYTE> bytes(size);
    require(profile->GetProfileBytes(size, bytes.data(), &size));
    constexpr BYTE rgb[]{'R', 'G', 'B', ' '};
    return size >= 20 && std::equal(std::begin(rgb), std::end(rgb), bytes.begin() + 16);
}

ComPtr<IWICBitmapSource> bgra(IWICImagingFactory* factory, IWICBitmapFrameDecode* frame, Image& image) {
    if (image.profile && !rgbProfile(image.profile.Get())) {
        ComPtr<IWICColorContext> srgb;
        ComPtr<IWICColorTransform> transform;
        require(factory->CreateColorContext(&srgb));
        require(srgb->InitializeFromExifColorSpace(1));
        require(factory->CreateColorTransformer(&transform));
        require(transform->Initialize(frame, image.profile.Get(), srgb.Get(), GUID_WICPixelFormat32bppBGRA));
        image.profile = std::move(srgb);
        return transform;
    }
    ComPtr<IWICFormatConverter> converter;
    require(factory->CreateFormatConverter(&converter));
    require(converter->Initialize(frame, GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom));
    return converter;
}

Image decode(IWICImagingFactory* factory, IWICBitmapDecoder* decoder, std::stop_token stop) {
    ComPtr<IWICBitmapFrameDecode> frame;
    require(decoder->GetFrame(0, &frame));
    UINT width = 0, height = 0;
    require(frame->GetSize(&width, &height));
    checkSize(width, height);
    stopIfAsked(stop);
    Image image;
    double dpiX = 0, dpiY = 0;
    if (SUCCEEDED(frame->GetResolution(&dpiX, &dpiY)) && dpiX > 0 && dpiY > 0) {
        image.dpiX = dpiX;
        image.dpiY = dpiY;
    }
    image.profile = profileOf(factory, frame.Get());
    auto source = bgra(factory, frame.Get(), image);
    const auto angle = orientation(frame.Get());
    if (angle != 1) {
        constexpr int transforms[]{0, 0, WICBitmapTransformFlipHorizontal, WICBitmapTransformRotate180,
            WICBitmapTransformFlipVertical, WICBitmapTransformRotate270 | WICBitmapTransformFlipHorizontal,
            WICBitmapTransformRotate90, WICBitmapTransformRotate90 | WICBitmapTransformFlipHorizontal, WICBitmapTransformRotate270};
        ComPtr<IWICBitmapFlipRotator> rotation;
        require(factory->CreateBitmapFlipRotator(&rotation));
        require(rotation->Initialize(source.Get(), static_cast<WICBitmapTransformOptions>(transforms[angle])));
        source = rotation;
        require(source->GetSize(&width, &height));
        if (angle >= 5) std::swap(image.dpiX, image.dpiY);
    }
    image.width = static_cast<int>(width);
    image.height = static_cast<int>(height);
    image.bgra.resize(std::size_t(width) * height * 4);
    require(source->CopyPixels(nullptr, width * 4, static_cast<UINT>(image.bgra.size()), image.bgra.data()));
    return image;
}

ComPtr<IWICBitmapDecoder> decoderFor(IWICImagingFactory* factory, const Path& input) {
    ComPtr<IWICBitmapDecoder> decoder;
    if (FAILED(factory->CreateDecoderFromFilename(input.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &decoder)))
        return {};
    return decoder;
}

std::wstring fallbackCoder(std::string_view format) {
    if (format == "heif" || format == "heic" || format == "avif") return L"HEIC:";
    if (format == "jpg") return L"JPEG:";
    if (format == "png" || format == "bmp" || format == "tiff" || format == "gif" || format == "webp" ||
        format == "jxl" || format == "tga" || format == "psd" || format == "jp2")
        return std::wstring(format.begin(), format.end()) + L":";
    throw Failure{"error.convert.picture"};
}

void magick(const Path& program, const std::vector<std::wstring>& args, std::stop_token stop,
    const std::function<void(std::string_view)>& line = {}) {
    const auto result = runEngine(program, args, stop, std::chrono::minutes(5), line);
    stopIfAsked(stop);
    if (!result.error.empty() || result.exitCode != 0) throw Failure{"error.convert.picture"};
}

Image fallback(IWICImagingFactory* factory, const Path& input, std::stop_token stop) {
    stopIfAsked(stop);
    const auto coder = fallbackCoder(detectFormat(input));
    const auto program = engine("imagemagick");
    if (program.empty()) throw Failure{"error.convert.engine_absent", "ImageMagick"};
    const WorkFolder folder(temporaryFolder());
    if (folder.path().empty()) throw Failure{"error.convert.output"};
    const auto source = folder.path() / L"source";
    const auto png = folder.path() / L"decoded.png";
    std::error_code error;
    if (!std::filesystem::copy_file(input, source, error)) throw Failure{"error.convert.input"};
    const auto firstFrame = coder + source.native() + L"[0]";
    UINT width = 0, height = 0;
    magick(program, {L"identify", L"-ping", L"-format", L"%w %h\n", firstFrame}, stop, [&](std::string_view line) {
        const auto space = line.find(' ');
        if (space == line.npos || width) return;
        std::from_chars(line.data(), line.data() + space, width);
        std::from_chars(line.data() + space + 1, line.data() + line.size(), height);
    });
    checkSize(width, height);
    magick(program, {L"-limit", L"memory", L"512MiB", L"-limit", L"map", L"512MiB", firstFrame,
        L"-auto-orient", L"+profile", L"exif", L"PNG32:" + png.native()}, stop);
    const auto decoder = decoderFor(factory, png);
    if (!decoder) throw Failure{"error.convert.picture"};
    return decode(factory, decoder.Get(), stop);
}

}

Image read(IWICImagingFactory* factory, const Path& input, std::stop_token stop) {
    if (const auto decoder = decoderFor(factory, input)) {
        try {
            return decode(factory, decoder.Get(), stop);
        } catch (const Failure& failure) {
            if (failure.key != "error.convert.picture") throw;
        }
    }
    return fallback(factory, input, stop);
}

void write(IWICImagingFactory* factory, const Path& path, const Image& image, std::stop_token stop) {
    constexpr auto output = "error.convert.output";
    ComPtr<IWICStream> stream;
    require(factory->CreateStream(&stream), output);
    require(stream->InitializeFromFilename(path.c_str(), GENERIC_WRITE), output);
    ComPtr<IWICBitmapEncoder> encoder;
    require(factory->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder), output);
    require(encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache), output);
    ComPtr<IWICBitmapFrameEncode> frame;
    ComPtr<IPropertyBag2> options;
    require(encoder->CreateNewFrame(&frame, &options), output);
    require(frame->Initialize(options.Get()), output);
    require(frame->SetSize(image.width, image.height), output);
    require(frame->SetResolution(image.dpiX, image.dpiY), output);
    GUID format = GUID_WICPixelFormat32bppBGRA;
    require(frame->SetPixelFormat(&format), output);
    if (format != GUID_WICPixelFormat32bppBGRA) throw Failure{output};
    if (image.profile) {
        auto* profile = image.profile.Get();
        require(frame->SetColorContexts(1, &profile), output);
    }
    constexpr UINT rows = 32;
    const UINT stride = image.width * 4;
    for (UINT y = 0; y < static_cast<UINT>(image.height); y += rows) {
        stopIfAsked(stop);
        const UINT count = std::min(rows, static_cast<UINT>(image.height) - y);
        require(frame->WritePixels(count, stride, count * stride,
            const_cast<BYTE*>(image.bgra.data() + std::size_t(y) * stride)), output);
    }
    require(frame->Commit(), output);
    require(encoder->Commit(), output);
}

}
