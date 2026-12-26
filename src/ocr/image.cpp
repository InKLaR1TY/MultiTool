#include "detail.h"

#include <windows.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <algorithm>
#include <initializer_list>

namespace mt::ocr::detail {
namespace {

using Microsoft::WRL::ComPtr;

bool startsWith(std::span<const std::byte> bytes, std::initializer_list<unsigned char> signature) {
    return bytes.size() >= signature.size() && std::equal(signature.begin(), signature.end(), bytes.begin(),
        [](auto expected, auto actual) { return expected == std::to_integer<unsigned char>(actual); });
}

const CLSID& decoderClass(std::span<const std::byte> bytes) {
    if (startsWith(bytes, {0x89, 'P', 'N', 'G', 13, 10, 26, 10})) return CLSID_WICPngDecoder;
    if (startsWith(bytes, {0xff, 0xd8})) return CLSID_WICJpegDecoder;
    if (startsWith(bytes, {'B', 'M'})) return CLSID_WICBmpDecoder;
    if (startsWith(bytes, {'I', 'I', 42, 0}) || startsWith(bytes, {'M', 'M', 0, 42})) return CLSID_WICTiffDecoder;
    if (startsWith(bytes, {'G', 'I', 'F', '8', '7', 'a'}) || startsWith(bytes, {'G', 'I', 'F', '8', '9', 'a'}))
        return CLSID_WICGifDecoder;
    throw Issue{"error.ocr.unsupported_image"};
}

void require(HRESULT result) {
    if (result == E_OUTOFMEMORY) throw Issue{"error.ocr.memory"};
    if (FAILED(result)) throw Issue{"error.ocr.decode_failed"};
}

Image grayscale(const ComPtr<IWICFormatConverter>& converter, UINT width, UINT height, const Control& control) {
    const UINT stride = width * 4;
    std::vector<std::uint8_t> color(static_cast<std::size_t>(stride) * height);
    check(control);
    require(converter->CopyPixels(nullptr, stride, static_cast<UINT>(color.size()), color.data()));
    check(control);
    Image image{static_cast<int>(width), static_cast<int>(height), {}};
    image.pixels.resize(static_cast<std::size_t>(width) * height);
    for (UINT y = 0; y < height; ++y) {
        check(control);
        for (UINT x = 0; x < width; ++x) {
            const auto offset = static_cast<std::size_t>(y) * stride + x * 4;
            const unsigned luma = (29u * color[offset] + 150u * color[offset + 1] + 77u * color[offset + 2] + 128) >> 8;
            image.pixels[static_cast<std::size_t>(y) * width + x] =
                static_cast<std::uint8_t>(std::min(255u, luma + 255u - color[offset + 3]));
        }
    }
    return image;
}

void scaledRow(const Image& image, int x, int y, int scale, std::span<std::uint8_t> output) {
    const int row = y / scale;
    const int weightY = y % scale;
    const auto* top = image.pixels.data() + static_cast<std::size_t>(row) * image.width;
    const auto* bottomRow = weightY && row + 1 < image.height ? top + image.width : top;
    const int size = static_cast<int>(output.size());
    for (int i = 0; i < size; ++i) {
        const int column = (x + i) / scale;
        const int next = std::min(column + 1, image.width - 1);
        const int weightX = (x + i) % scale;
        const int topValue = (scale - weightX) * top[column] + weightX * top[next];
        const int bottomValue = (scale - weightX) * bottomRow[column] + weightX * bottomRow[next];
        output[i] = static_cast<std::uint8_t>(((scale - weightY) * topValue + weightY * bottomValue) / (scale * scale));
    }
}

}

Image decode(std::span<std::byte> encoded, const Control& control) {
    const auto& clsid = decoderClass(encoded);
    ComPtr<IWICImagingFactory> factory;
    require(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory)));
    ComPtr<IWICStream> stream;
    require(factory->CreateStream(&stream));
    require(stream->InitializeFromMemory(reinterpret_cast<BYTE*>(encoded.data()),
        static_cast<DWORD>(encoded.size())));
    ComPtr<IWICBitmapDecoder> decoder;
    require(CoCreateInstance(clsid, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&decoder)));
    check(control);
    require(decoder->Initialize(stream.Get(), WICDecodeMetadataCacheOnDemand));
    check(control);
    UINT count = 0;
    require(decoder->GetFrameCount(&count));
    check(control);
    if (count != 1) throw Issue{"error.ocr.frame_count"};
    ComPtr<IWICBitmapFrameDecode> frame;
    require(decoder->GetFrame(0, &frame));
    UINT width = 0;
    UINT height = 0;
    require(frame->GetSize(&width, &height));
    if (width > maxSide || height > maxSide || static_cast<std::size_t>(width) * height > maxPixels)
        throw Issue{"error.ocr.image_limit"};
    if (!width || !height) throw Issue{"error.ocr.decode_failed"};
    ComPtr<IWICFormatConverter> converter;
    require(factory->CreateFormatConverter(&converter));
    require(converter->Initialize(frame.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone,
        nullptr, 0, WICBitmapPaletteTypeCustom));
    return grayscale(converter, width, height, control);
}

void sample(const Image& image, const Tile& tile, int scale, std::span<std::uint8_t> output,
    std::size_t stride, const Control& control) {
    for (int y = 0; y < tile.height; ++y) {
        check(control);
        const auto row = output.subspan(static_cast<std::size_t>(y) * stride, tile.width);
        if (scale == 1) {
            const auto* source = image.pixels.data() + static_cast<std::size_t>(tile.y + y) * image.width + tile.x;
            std::copy_n(source, tile.width, row.begin());
        } else {
            scaledRow(image, tile.x, tile.y + y, scale, row);
        }
    }
}

}
