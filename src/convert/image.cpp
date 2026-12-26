#include "engine.h"

#include <propvarutil.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <algorithm>

namespace mt::convert {
namespace {

using Microsoft::WRL::ComPtr;

struct Apartment {
    HRESULT result = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    ~Apartment() { if (SUCCEEDED(result)) CoUninitialize(); }
};

struct Failure {
    HRESULT code;
};

void require(HRESULT code) {
    if (FAILED(code)) throw Failure{code};
}

struct Metadata {
    PROPVARIANT value{};
    ~Metadata() { PropVariantClear(&value); }
};

struct SourceTraits {
    bool alpha = false;
    bool deep = false;
    bool cmyk = false;
};

struct Reader {
    ComPtr<IWICImagingFactory> factory;
    ComPtr<IWICBitmapDecoder> decoder;

    explicit Reader(const std::filesystem::path& input) {
        require(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory)));
        require(factory->CreateDecoderFromFilename(input.c_str(), nullptr, GENERIC_READ,
            WICDecodeMetadataCacheOnDemand, &decoder));
    }
};

const GUID& container(std::string_view target) {
    if (target == "jpg") return GUID_ContainerFormatJpeg;
    if (target == "bmp") return GUID_ContainerFormatBmp;
    if (target == "tiff") return GUID_ContainerFormatTiff;
    if (target == "gif") return GUID_ContainerFormatGif;
    return GUID_ContainerFormatPng;
}

void configure(IPropertyBag2* options, std::string_view target) {
    PROPBAG2 property{};
    VARIANT value{};
    if (target == "jpg") {
        property.pstrName = const_cast<wchar_t*>(L"ImageQuality");
        value.vt = VT_R4;
        value.fltVal = 0.90F;
    } else if (target == "tiff") {
        property.pstrName = const_cast<wchar_t*>(L"TiffCompressionMethod");
        value.vt = VT_UI1;
        value.bVal = WICTiffCompressionLZW;
    } else {
        return;
    }
    require(options->Write(1, &property, &value));
}

unsigned metadataNumber(IWICBitmapFrameDecode* frame, const wchar_t* name) {
    ComPtr<IWICMetadataQueryReader> reader;
    if (FAILED(frame->GetMetadataQueryReader(&reader))) return 0;
    Metadata metadata;
    if (FAILED(reader->GetMetadataByName(name, &metadata.value))) return 0;
    if (metadata.value.vt == VT_UI2) return metadata.value.uiVal;
    return metadata.value.vt == VT_UI4 ? metadata.value.ulVal : 0;
}

SourceTraits inspect(IWICImagingFactory* factory, IWICBitmapSource* source) {
    WICPixelFormatGUID format{};
    require(source->GetPixelFormat(&format));
    ComPtr<IWICPalette> palette;
    require(factory->CreatePalette(&palette));
    if (SUCCEEDED(source->CopyPalette(palette.Get()))) {
        BOOL alpha = FALSE;
        require(palette->HasAlpha(&alpha));
        return {alpha != FALSE, false, false};
    }
    ComPtr<IWICComponentInfo> component;
    ComPtr<IWICPixelFormatInfo2> info;
    require(factory->CreateComponentInfo(format, &component));
    require(component.As(&info));
    BOOL alpha = FALSE;
    UINT bits = 0, channels = 0;
    require(info->SupportsTransparency(&alpha));
    require(info->GetBitsPerPixel(&bits));
    require(info->GetChannelCount(&channels));
    const bool cmyk = format == GUID_WICPixelFormat32bppCMYK || format == GUID_WICPixelFormat64bppCMYK ||
        format == GUID_WICPixelFormat40bppCMYKAlpha || format == GUID_WICPixelFormat80bppCMYKAlpha;
    return {alpha != FALSE, bits >= 48 || (channels == 1 && bits >= 16), cmyk};
}

ComPtr<IWICBitmapSource> converted(IWICImagingFactory* factory, IWICBitmapSource* source, const WICPixelFormatGUID& pixel) {
    ComPtr<IWICFormatConverter> converter;
    require(factory->CreateFormatConverter(&converter));
    require(converter->Initialize(source, pixel, WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom));
    return converter;
}

ComPtr<IWICColorContext> embeddedProfile(IWICImagingFactory* factory, IWICBitmapFrameDecode* frame) {
    UINT count = 0;
    if (FAILED(frame->GetColorContexts(0, nullptr, &count)) || !count) return {};
    std::vector<ComPtr<IWICColorContext>> contexts(count);
    std::vector<IWICColorContext*> raw;
    for (auto& context : contexts) {
        require(factory->CreateColorContext(&context));
        raw.push_back(context.Get());
    }
    if (FAILED(frame->GetColorContexts(count, raw.data(), &count))) return {};
    constexpr UINT adobeRgb = 2;
    for (const auto& context : contexts) {
        WICColorContextType type{};
        UINT space = 0;
        if (FAILED(context->GetType(&type))) continue;
        if (type == WICColorContextProfile) return context;
        if (type == WICColorContextExifColorSpace && SUCCEEDED(context->GetExifColorSpace(&space)) && space == adobeRgb)
            return context;
    }
    return {};
}

ComPtr<IWICBitmap> applyProfile(IWICImagingFactory* factory, IWICBitmapSource* source, IWICColorContext* profile,
    const WICPixelFormatGUID& pixel) {
    ComPtr<IWICColorContext> srgb;
    ComPtr<IWICColorTransform> transform;
    ComPtr<IWICBitmap> bitmap;
    if (FAILED(factory->CreateColorContext(&srgb)) || FAILED(srgb->InitializeFromExifColorSpace(1)) ||
        FAILED(factory->CreateColorTransformer(&transform)) ||
        FAILED(transform->Initialize(source, profile, srgb.Get(), pixel)) ||
        FAILED(factory->CreateBitmapFromSource(transform.Get(), WICBitmapCacheOnLoad, &bitmap))) return {};
    return bitmap;
}

ComPtr<IWICBitmap> toSrgb(IWICImagingFactory* factory, IWICBitmapFrameDecode* frame, const SourceTraits& traits,
    const WICPixelFormatGUID& pixel) {
    if (const auto profile = embeddedProfile(factory, frame)) {
        if (auto bitmap = applyProfile(factory, frame, profile.Get(), pixel)) return bitmap;
        if (!traits.cmyk) {
            if (auto bitmap = applyProfile(factory, converted(factory, frame, pixel).Get(), profile.Get(), pixel)) return bitmap;
        }
    }
    ComPtr<IWICBitmap> bitmap;
    require(factory->CreateBitmapFromSource(converted(factory, frame, pixel).Get(), WICBitmapCacheOnLoad, &bitmap));
    return bitmap;
}

ComPtr<IWICBitmapSource> oriented(IWICImagingFactory* factory, IWICBitmapSource* source, unsigned orientation) {
    constexpr int transforms[] = {
        WICBitmapTransformRotate0, WICBitmapTransformRotate0, WICBitmapTransformFlipHorizontal,
        WICBitmapTransformRotate180, WICBitmapTransformFlipVertical,
        WICBitmapTransformRotate270 | WICBitmapTransformFlipHorizontal, WICBitmapTransformRotate90,
        WICBitmapTransformRotate90 | WICBitmapTransformFlipHorizontal, WICBitmapTransformRotate270
    };
    if (orientation < 2 || orientation >= std::size(transforms)) return source;
    ComPtr<IWICBitmapFlipRotator> rotator;
    require(factory->CreateBitmapFlipRotator(&rotator));
    require(rotator->Initialize(source, static_cast<WICBitmapTransformOptions>(transforms[orientation])));
    return rotator;
}

void blendOverWhite(IWICBitmap* bitmap) {
    UINT width = 0, height = 0;
    require(bitmap->GetSize(&width, &height));
    const WICRect area{0, 0, static_cast<INT>(width), static_cast<INT>(height)};
    ComPtr<IWICBitmapLock> lock;
    require(bitmap->Lock(&area, WICBitmapLockRead | WICBitmapLockWrite, &lock));
    UINT stride = 0, size = 0;
    BYTE* data = nullptr;
    require(lock->GetStride(&stride));
    require(lock->GetDataPointer(&size, &data));
    for (UINT y = 0; y < height; ++y) {
        auto* pixel = data + static_cast<std::size_t>(y) * stride;
        for (UINT x = 0; x < width; ++x, pixel += 4) {
            const unsigned alpha = pixel[3];
            for (unsigned channel = 0; channel < 3; ++channel)
                pixel[channel] = static_cast<BYTE>((pixel[channel] * alpha + 255 * (255 - alpha) + 127) / 255);
            pixel[3] = 255;
        }
    }
}

void writeTransparentIndex(IWICBitmapFrameEncode* frame, IWICPalette* palette) {
    UINT count = 0;
    require(palette->GetColorCount(&count));
    std::vector<WICColor> colors(count);
    require(palette->GetColors(count, colors.data(), &count));
    const auto clear = std::ranges::find_if(colors, [](WICColor color) { return color >> 24 == 0; });
    if (clear == colors.end()) return;
    ComPtr<IWICMetadataQueryWriter> writer;
    require(frame->GetMetadataQueryWriter(&writer));
    PROPVARIANT value{};
    value.vt = VT_BOOL;
    value.boolVal = VARIANT_TRUE;
    require(writer->SetMetadataByName(L"/grctlext/TransparencyFlag", &value));
    value = {};
    value.vt = VT_UI1;
    value.bVal = static_cast<UCHAR>(clear - colors.begin());
    require(writer->SetMetadataByName(L"/grctlext/TransparentColorIndex", &value));
}

void encode(const std::filesystem::path& input, const std::filesystem::path& output, std::string_view target,
    std::stop_token stop, UINT index) {
    const Reader reader(input);
    auto* factory = reader.factory.Get();
    ComPtr<IWICBitmapFrameDecode> decoded;
    require(reader.decoder->GetFrame(index, &decoded));

    const auto traits = inspect(factory, decoded.Get());
    const bool deep = traits.deep && (target == "png" || target == "tiff");
    const auto& working = deep ? (traits.alpha ? GUID_WICPixelFormat64bppRGBA : GUID_WICPixelFormat48bppRGB)
        : (traits.alpha ? GUID_WICPixelFormat32bppBGRA : GUID_WICPixelFormat24bppBGR);
    const auto bitmap = toSrgb(factory, decoded.Get(), traits, working);
    if (traits.alpha && (target == "jpg" || target == "bmp")) blendOverWhite(bitmap.Get());
    const auto source = oriented(factory, bitmap.Get(), metadataNumber(decoded.Get(), L"System.Photo.Orientation"));
    if (stop.stop_requested()) throw Failure{HRESULT_FROM_WIN32(ERROR_CANCELLED)};

    ComPtr<IWICStream> stream;
    require(factory->CreateStream(&stream));
    require(stream->InitializeFromFilename(output.c_str(), GENERIC_WRITE));
    ComPtr<IWICBitmapEncoder> encoder;
    require(factory->CreateEncoder(container(target), nullptr, &encoder));
    require(encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache));
    ComPtr<IWICBitmapFrameEncode> frame;
    ComPtr<IPropertyBag2> options;
    require(encoder->CreateNewFrame(&frame, &options));
    configure(options.Get(), target);
    require(frame->Initialize(options.Get()));
    UINT width = 0, height = 0;
    require(source->GetSize(&width, &height));
    require(frame->SetSize(width, height));

    const bool gif = target == "gif";
    WICPixelFormatGUID pixel = gif ? GUID_WICPixelFormat8bppIndexed :
        target == "jpg" || target == "bmp" ? GUID_WICPixelFormat24bppBGR : working;
    require(frame->SetPixelFormat(&pixel));
    ComPtr<IWICFormatConverter> converter;
    require(factory->CreateFormatConverter(&converter));
    if (gif) {
        ComPtr<IWICPalette> palette;
        require(factory->CreatePalette(&palette));
        require(palette->InitializeFromBitmap(source.Get(), 256, traits.alpha));
        require(frame->SetPalette(palette.Get()));
        if (traits.alpha) writeTransparentIndex(frame.Get(), palette.Get());
        require(converter->Initialize(source.Get(), pixel, WICBitmapDitherTypeErrorDiffusion, palette.Get(),
            traits.alpha ? 50.0 : 0.0, WICBitmapPaletteTypeCustom));
    } else {
        require(converter->Initialize(source.Get(), pixel, WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom));
    }
    require(frame->WriteSource(converter.Get(), nullptr));
    require(frame->Commit());
    require(encoder->Commit());
}

}

std::vector<UINT> imageFrames(const std::filesystem::path& input) {
    const Apartment apartment;
    try {
        const Reader reader(input);
        GUID format{};
        UINT count = 0;
        require(reader.decoder->GetContainerFormat(&format));
        require(reader.decoder->GetFrameCount(&count));
        std::vector<UINT> frames;
        unsigned long long largest = 0;
        for (UINT index = 0; index < count; ++index) {
            if (format == GUID_ContainerFormatIco || format == GUID_ContainerFormatTiff) {
                ComPtr<IWICBitmapFrameDecode> frame;
                if (FAILED(reader.decoder->GetFrame(index, &frame))) continue;
                if (format == GUID_ContainerFormatIco) {
                    UINT width = 0, height = 0;
                    if (FAILED(frame->GetSize(&width, &height))) continue;
                    const auto area = static_cast<unsigned long long>(width) * height;
                    if (area <= largest) continue;
                    largest = area;
                    frames.clear();
                } else if (metadataNumber(frame.Get(), L"/ifd/{ushort=254}") & 1) {
                    continue;
                }
            }
            frames.push_back(index);
        }
        if (!frames.empty()) return frames;
    } catch (const Failure&) {
        return {0};
    }
    return {0};
}

HRESULT encodeImage(const std::filesystem::path& input, const std::filesystem::path& output,
    std::string_view target, std::stop_token stop, UINT frame) {
    const Apartment apartment;
    if (FAILED(apartment.result) && apartment.result != RPC_E_CHANGED_MODE) return apartment.result;
    try {
        encode(input, output, target, stop, frame);
        return S_OK;
    } catch (const Failure& failure) {
        return failure.code;
    }
}

}
