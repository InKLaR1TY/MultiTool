#include "image.h"

#include "shared/paths.h"
#include "shared/strings.h"
#include "shared/temp_marker.h"

#include <objidl.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <algorithm>
#include <cstring>
#include <format>

namespace mt::screen {
namespace {

using Microsoft::WRL::ComPtr;

ComPtr<IWICImagingFactory> factory() {
    ComPtr<IWICImagingFactory> value;
    CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&value));
    return value;
}

bool refuse(std::string* error, HRESULT code) {
    if (error) *error = std::to_string(static_cast<unsigned long>(code));
    return false;
}

bool setClipboardBytes(UINT format, const void* first, std::size_t firstSize, const void* second = nullptr, std::size_t secondSize = 0) {
    const HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, firstSize + secondSize);
    if (!memory) return false;
    auto* target = static_cast<std::byte*>(GlobalLock(memory));
    if (target) {
        std::memcpy(target, first, firstSize);
        if (secondSize) std::memcpy(target + firstSize, second, secondSize);
        GlobalUnlock(memory);
        if (SetClipboardData(format, memory)) return true;
    }
    GlobalFree(memory);
    return false;
}

std::optional<Image> readFrame(IWICImagingFactory* wic, IWICBitmapDecoder* decoder) {
    ComPtr<IWICBitmapFrameDecode> frame;
    ComPtr<IWICFormatConverter> converter;
    UINT width = 0, height = 0;
    if (FAILED(decoder->GetFrame(0, &frame)) || FAILED(wic->CreateFormatConverter(&converter)) ||
        FAILED(converter->Initialize(frame.Get(), GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone, nullptr, 0,
            WICBitmapPaletteTypeCustom)) || FAILED(converter->GetSize(&width, &height))) return std::nullopt;
    if (!width || !height || std::uint64_t(width) * height > 200'000'000) return std::nullopt;
    Image image(static_cast<int>(width), static_cast<int>(height));
    if (FAILED(converter->CopyPixels(nullptr, width * 4, static_cast<UINT>(image.pixels.size() * 4),
        reinterpret_cast<BYTE*>(image.pixels.data())))) return std::nullopt;
    return image;
}

}

Image::Image(int w, int h, std::uint32_t color)
    : width(std::max(0, w)), height(std::max(0, h)), pixels(static_cast<std::size_t>(width) * height, color) {}

RECT clip(RECT area, const Image& image) {
    if (area.left > area.right) std::swap(area.left, area.right);
    if (area.top > area.bottom) std::swap(area.top, area.bottom);
    area.left = std::clamp<LONG>(area.left, 0, image.width);
    area.right = std::clamp<LONG>(area.right, 0, image.width);
    area.top = std::clamp<LONG>(area.top, 0, image.height);
    area.bottom = std::clamp<LONG>(area.bottom, 0, image.height);
    return area;
}

Image crop(const Image& image, RECT area) {
    area = clip(area, image);
    if (area.right == area.left || area.bottom == area.top) return {};
    Image result(area.right - area.left, area.bottom - area.top);
    for (int y = 0; y < result.height; ++y) {
        const auto* source = &image.pixels[static_cast<std::size_t>(area.top + y) * image.width + area.left];
        std::copy_n(source, result.width, &result.pixels[static_cast<std::size_t>(y) * result.width]);
    }
    return result;
}

void pixelate(Image& image, RECT area, int block) {
    area = clip(area, image);
    block = std::max(2, block);
    for (int top = area.top; top < area.bottom; top += block) {
        for (int left = area.left; left < area.right; left += block) {
            const int right = std::min<int>(area.right, left + block), bottom = std::min<int>(area.bottom, top + block);
            std::uint64_t red = 0, green = 0, blue = 0, count = 0;
            for (int y = top; y < bottom; ++y) for (int x = left; x < right; ++x) {
                const auto color = image.at(x, y);
                red += (color >> 16) & 255;
                green += (color >> 8) & 255;
                blue += color & 255;
                ++count;
            }
            const auto mean = 0xFF000000u | static_cast<std::uint32_t>(red / count) << 16 |
                static_cast<std::uint32_t>(green / count) << 8 | static_cast<std::uint32_t>(blue / count);
            for (int y = top; y < bottom; ++y) for (int x = left; x < right; ++x) image.at(x, y) = mean;
        }
    }
}

Image doubled(const Image& image) {
    Image result(image.width * 2, image.height * 2);
    for (int y = 0; y < result.height; ++y)
        for (int x = 0; x < result.width; ++x) result.at(x, y) = image.at(x / 2, y / 2);
    return result;
}

std::vector<std::byte> encode(const Image& image, std::string_view format, std::string* error) {
    const auto wic = factory();
    ComPtr<IStream> stream;
    ComPtr<IWICBitmapEncoder> encoder;
    ComPtr<IWICBitmapFrameEncode> frame;
    ComPtr<IPropertyBag2> options;
    ComPtr<IWICBitmap> bitmap;
    ComPtr<IWICFormatConverter> converter;
    const bool jpeg = format == "jpg";
    HRESULT code = wic && !image.empty() ? CreateStreamOnHGlobal(nullptr, TRUE, &stream) : E_INVALIDARG;
    if (SUCCEEDED(code)) code = wic->CreateEncoder(jpeg ? GUID_ContainerFormatJpeg : format == "bmp" ? GUID_ContainerFormatBmp : format == "tif" ? GUID_ContainerFormatTiff : GUID_ContainerFormatPng, nullptr, &encoder);
    if (SUCCEEDED(code)) code = encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache);
    if (SUCCEEDED(code)) code = encoder->CreateNewFrame(&frame, &options);
    if (SUCCEEDED(code) && jpeg) {
        PROPBAG2 name{};
        name.pstrName = const_cast<LPOLESTR>(L"ImageQuality");
        VARIANT quality{};
        quality.vt = VT_R4;
        quality.fltVal = 0.92f;
        code = options->Write(1, &name, &quality);
    }
    if (SUCCEEDED(code)) code = frame->Initialize(options.Get());
    if (SUCCEEDED(code)) code = frame->SetSize(image.width, image.height);
    WICPixelFormatGUID pixel = GUID_WICPixelFormat24bppBGR;
    if (SUCCEEDED(code)) code = frame->SetPixelFormat(&pixel);
    if (SUCCEEDED(code)) code = wic->CreateBitmapFromMemory(image.width, image.height, GUID_WICPixelFormat32bppBGR,
        image.width * 4, static_cast<UINT>(image.pixels.size() * 4),
        reinterpret_cast<BYTE*>(const_cast<std::uint32_t*>(image.pixels.data())), &bitmap);
    if (SUCCEEDED(code)) code = wic->CreateFormatConverter(&converter);
    if (SUCCEEDED(code)) code = converter->Initialize(bitmap.Get(), pixel, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom);
    if (SUCCEEDED(code)) code = frame->WriteSource(converter.Get(), nullptr);
    if (SUCCEEDED(code)) code = frame->Commit();
    if (SUCCEEDED(code)) code = encoder->Commit();
    STATSTG size{};
    if (SUCCEEDED(code)) code = stream->Stat(&size, STATFLAG_NONAME);
    if (FAILED(code)) {
        refuse(error, code);
        return {};
    }
    std::vector<std::byte> bytes(static_cast<std::size_t>(size.cbSize.QuadPart));
    ULONG read = 0;
    code = stream->Seek({}, STREAM_SEEK_SET, nullptr);
    if (SUCCEEDED(code)) code = stream->Read(bytes.data(), static_cast<ULONG>(bytes.size()), &read);
    if (FAILED(code) || read != bytes.size()) {
        refuse(error, FAILED(code) ? code : E_FAIL);
        return {};
    }
    return bytes;
}

std::optional<Image> decode(const std::vector<std::byte>& bytes) {
    const auto wic = factory();
    ComPtr<IWICStream> stream;
    ComPtr<IWICBitmapDecoder> decoder;
    if (!wic || bytes.empty() || FAILED(wic->CreateStream(&stream)) || FAILED(stream->InitializeFromMemory(
        reinterpret_cast<BYTE*>(const_cast<std::byte*>(bytes.data())), static_cast<DWORD>(bytes.size()))) ||
        FAILED(wic->CreateDecoderFromStream(stream.Get(), nullptr, WICDecodeMetadataCacheOnDemand, &decoder))) return std::nullopt;
    return readFrame(wic.Get(), decoder.Get());
}

std::optional<Image> load(const std::filesystem::path& file) {
    const auto wic = factory();
    ComPtr<IWICBitmapDecoder> decoder;
    if (!wic || FAILED(wic->CreateDecoderFromFilename(file.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &decoder)))
        return std::nullopt;
    return readFrame(wic.Get(), decoder.Get());
}

bool save(const Image& image, const std::filesystem::path& file, std::string* error) {
    const auto extension = asciiLower(wideToUtf8(file.extension().native()).value_or(""));
    const auto bytes = encode(image, extension == ".jpg" || extension == ".jpeg" ? "jpg" : extension == ".bmp" ? "bmp" : extension == ".tif" || extension == ".tiff" ? "tif" : "png", error);
    if (bytes.empty()) return false;
    return writeFileAtomic(file, {reinterpret_cast<const char*>(bytes.data()), bytes.size()}, error);
}

std::filesystem::path freeName(const std::filesystem::path& folder, std::wstring_view stem, std::wstring_view extension) {
    std::error_code error;
    for (int number = 1; number < 10000; ++number) {
        auto file = folder / (std::wstring(stem) + (number == 1 ? L"" : std::format(L" ({})", number)) + std::wstring(extension));
        if (!std::filesystem::exists(file, error)) return file;
    }
    return folder / (std::wstring(stem) + std::format(L" {}", GetTickCount64()) + std::wstring(extension));
}

bool copyToClipboard(HWND owner, const Image& image) {
    const auto png = encode(image, "png");
    if (png.empty()) return false;
    bool open = false;
    for (int attempt = 0; attempt < 20 && !(open = OpenClipboard(owner) != FALSE); ++attempt) Sleep(25);
    if (!open) return false;
    BITMAPINFOHEADER header{sizeof(header), image.width, image.height, 1, 32, BI_RGB};
    header.biSizeImage = static_cast<DWORD>(image.pixels.size() * 4);
    std::vector<std::uint32_t> rows(image.pixels.size());
    for (int y = 0; y < image.height; ++y)
        std::copy_n(&image.pixels[static_cast<std::size_t>(y) * image.width], image.width,
            &rows[static_cast<std::size_t>(image.height - 1 - y) * image.width]);
    bool done = EmptyClipboard() != FALSE;
    done = done && setClipboardBytes(RegisterClipboardFormatW(L"PNG"), png.data(), png.size());
    done = done && setClipboardBytes(CF_DIB, &header, sizeof(header), rows.data(), rows.size() * 4);
    CloseClipboard();
    return done;
}

}
