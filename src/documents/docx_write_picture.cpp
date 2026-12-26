#include "docx_write_detail.h"
#include "html_read_picture.h"
#include "write.h"

#include <windows.h>
#include <objidl.h>
#include <shlwapi.h>
#include <wincodec.h>
#include <wrl/client.h>

namespace mt::documents::docx_text_detail {
namespace {

using Microsoft::WRL::ComPtr;

class Apartment {
public:
    Apartment() : status_(CoInitializeEx(nullptr, COINIT_MULTITHREADED)) {}
    ~Apartment() { if (SUCCEEDED(status_)) CoUninitialize(); }
    Apartment(const Apartment&) = delete;
    Apartment& operator=(const Apartment&) = delete;
    bool ready() const { return SUCCEEDED(status_) || status_ == RPC_E_CHANGED_MODE; }

private:
    HRESULT status_;
};

ComPtr<IWICImagingFactory> imagingFactory() {
    constexpr CLSID factoryId{0xcacaf262, 0x9370, 0x4615, {0xa1, 0x3b, 0x9f, 0x55, 0x39, 0xda, 0x4c, 0x0a}};
    ComPtr<IWICImagingFactory> factory;
    if (FAILED(CoCreateInstance(factoryId, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(factory.GetAddressOf())))) return {};
    return factory;
}

std::optional<Picture> toPng(IWICImagingFactory& factory, IWICBitmapSource& frame, UINT width, UINT height) {
    constexpr GUID png{0x1b7cfaf4, 0x713f, 0x473c, {0xbb, 0xcd, 0x61, 0x37, 0x42, 0x5f, 0xae, 0xaf}};
    ComPtr<IStream> output;
    ComPtr<IWICBitmapEncoder> encoder;
    ComPtr<IWICBitmapFrameEncode> image;
    if (FAILED(CreateStreamOnHGlobal(nullptr, TRUE, &output)) ||
        FAILED(factory.CreateEncoder(png, nullptr, &encoder)) ||
        FAILED(encoder->Initialize(output.Get(), WICBitmapEncoderNoCache)) ||
        FAILED(encoder->CreateNewFrame(&image, nullptr)) ||
        FAILED(image->Initialize(nullptr)) || FAILED(image->SetSize(width, height)) ||
        FAILED(image->WriteSource(&frame, nullptr)) || FAILED(image->Commit()) || FAILED(encoder->Commit())) return {};
    STATSTG state{};
    HGLOBAL memory = nullptr;
    if (FAILED(output->Stat(&state, STATFLAG_NONAME)) || state.cbSize.QuadPart > maxPartBytes ||
        FAILED(GetHGlobalFromStream(output.Get(), &memory))) return {};
    const auto* bytes = static_cast<const std::uint8_t*>(GlobalLock(memory));
    if (!bytes) return {};
    struct Unlock {
        HGLOBAL memory;
        ~Unlock() { GlobalUnlock(memory); }
    } unlock{memory};
    return Picture{{}, "image/png", formats::Bytes(bytes, bytes + static_cast<std::size_t>(state.cbSize.QuadPart))};
}

std::string extension(std::string_view type) {
    if (type == "image/png") return "png";
    if (type == "image/jpeg") return "jpg";
    if (type == "image/gif") return "gif";
    if (type == "image/bmp") return "bmp";
    return {};
}

}

WordPicture wordPicture(const Picture& source, std::stop_token stop) {
    checkStop(stop);
    WordPicture result;
    if (source.bytes.empty() || source.bytes.size() > maxPartBytes) return result;
    auto type = detectedPictureType(source.bytes);
    if (type.empty() || type == "image/svg+xml") return result;
    const Picture* picture = &source;
    if (oneOf(type, {"image/emf", "image/wmf", "image/tiff"})) {
        if (source.type == type) {
            auto ready = browserPicture(source);
            if (!ready) return {};
            result.converted = std::move(*ready);
        } else {
            auto ready = browserPicture(Picture{source.name, type, source.bytes});
            if (!ready) return {};
            result.converted = std::move(*ready);
        }
        picture = &*result.converted;
        type = picture->type;
    }
    checkStop(stop);
    const Apartment apartment;
    if (!apartment.ready()) return {};
    const auto factory = imagingFactory();
    if (!factory) return {};
    ComPtr<IStream> stream;
    ComPtr<IWICBitmapDecoder> decoder;
    ComPtr<IWICBitmapFrameDecode> frame;
    stream.Attach(SHCreateMemStream(picture->bytes.data(), static_cast<UINT>(picture->bytes.size())));
    if (!stream || FAILED(factory->CreateDecoderFromStream(stream.Get(), nullptr, WICDecodeMetadataCacheOnDemand, &decoder)) ||
        FAILED(decoder->GetFrame(0, &frame))) return {};
    UINT width = 0, height = 0;
    if (FAILED(frame->GetSize(&width, &height)) || !width || !height || width > 32768 || height > 32768 ||
        static_cast<std::uint64_t>(width) * height > 64000000) return {};
    result.extension = extension(type);
    if (result.extension.empty()) {
        if (type != "image/webp") return {};
        result.converted = toPng(*factory.Get(), *frame.Get(), width, height);
        if (!result.converted) return {};
        result.extension = "png";
    }
    checkStop(stop);
    result.widthPt = width * 0.75;
    result.heightPt = height * 0.75;
    return result;
}

}
