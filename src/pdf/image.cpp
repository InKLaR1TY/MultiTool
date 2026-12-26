#include "pdfium.h"

#include <wincodec.h>
#include <wrl/client.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>

namespace mt::pdf {
namespace {

using namespace detail;
using Microsoft::WRL::ComPtr;

constexpr int gray = 1;
constexpr int bgr = 2;
constexpr int bgrx = 3;
constexpr int bgra = 4;
constexpr int premultiplied = 5;

void imageResult(HRESULT result) {
    require(SUCCEEDED(result), "error.pdf.image");
}

class ComApartment {
public:
    ComApartment() : result_(CoInitializeEx(nullptr, COINIT_MULTITHREADED)) {
        if (result_ != RPC_E_CHANGED_MODE) imageResult(result_);
    }
    ~ComApartment() { if (SUCCEEDED(result_)) CoUninitialize(); }
    ComApartment(const ComApartment&) = delete;
    ComApartment& operator=(const ComApartment&) = delete;

private:
    HRESULT result_;
};

class Imaging {
public:
    Imaging() {
        imageResult(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory_)));
    }
    IWICImagingFactory* operator->() const noexcept { return factory_.Get(); }

private:
    ComApartment apartment_;
    ComPtr<IWICImagingFactory> factory_;
};

const GUID& pixelFormat(int format) {
    switch (format) {
    case gray: return GUID_WICPixelFormat8bppGray;
    case bgr: return GUID_WICPixelFormat24bppBGR;
    case bgrx: return GUID_WICPixelFormat32bppBGR;
    case bgra: return GUID_WICPixelFormat32bppBGRA;
    case premultiplied: return GUID_WICPixelFormat32bppPBGRA;
    default: fail("error.pdf.image");
    }
}

struct Pixels {
    UINT width;
    UINT height;
    UINT stride;
    UINT size;
    int format;
    BYTE* data;
};

Pixels pixels(const Pdfium& api, void* bitmap) {
    const int width = api.FPDFBitmap_GetWidth(bitmap);
    const int height = api.FPDFBitmap_GetHeight(bitmap);
    const int stride = api.FPDFBitmap_GetStride(bitmap);
    const int format = api.FPDFBitmap_GetFormat(bitmap);
    validateRaster(width, height);
    const int channels = format == gray ? 1 : format == bgr ? 3 : 4;
    const auto size = static_cast<std::uint64_t>(stride) * static_cast<std::uint64_t>(height);
    auto* data = static_cast<BYTE*>(api.FPDFBitmap_GetBuffer(bitmap));
    require(data && stride >= width * channels && size <= std::numeric_limits<UINT>::max(), "error.pdf.image");
    return {static_cast<UINT>(width), static_cast<UINT>(height), static_cast<UINT>(stride), static_cast<UINT>(size), format, data};
}

void encode(const Imaging& imaging, const Pixels& raster, const Path& output, ImageFormat format, double dpi,
    double quality, const Control& control) {
    ComPtr<IWICBitmap> bitmap;
    imageResult(imaging->CreateBitmapFromMemory(raster.width, raster.height, pixelFormat(raster.format),
        raster.stride, raster.size, raster.data, &bitmap));
    ComPtr<IWICStream> file;
    imageResult(imaging->CreateStream(&file));
    imageResult(file->InitializeFromFilename(output.c_str(), GENERIC_WRITE));
    ComPtr<IWICBitmapEncoder> encoder;
    const bool jpeg = format == ImageFormat::Jpeg;
    imageResult(imaging->CreateEncoder(jpeg ? GUID_ContainerFormatJpeg : GUID_ContainerFormatPng, nullptr, &encoder));
    imageResult(encoder->Initialize(file.Get(), WICBitmapEncoderNoCache));

    ComPtr<IWICBitmapFrameEncode> frame;
    ComPtr<IPropertyBag2> options;
    imageResult(encoder->CreateNewFrame(&frame, &options));
    if (jpeg) {
        wchar_t name[] = L"ImageQuality";
        PROPBAG2 property{};
        property.pstrName = name;
        VARIANT value{};
        value.vt = VT_R4;
        value.fltVal = static_cast<float>(quality);
        imageResult(options->Write(1, &property, &value));
    }
    imageResult(frame->Initialize(options.Get()));
    imageResult(frame->SetSize(raster.width, raster.height));
    imageResult(frame->SetResolution(dpi, dpi));
    auto pixel = jpeg || raster.format == bgrx ? GUID_WICPixelFormat24bppBGR :
        raster.format == premultiplied ? GUID_WICPixelFormat32bppBGRA : pixelFormat(raster.format);
    imageResult(frame->SetPixelFormat(&pixel));
    ComPtr<IWICFormatConverter> converted;
    imageResult(imaging->CreateFormatConverter(&converted));
    imageResult(converted->Initialize(bitmap.Get(), pixel, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom));
    check(control);
    imageResult(frame->WriteSource(converted.Get(), nullptr));
    check(control);
    imageResult(frame->Commit());
    imageResult(encoder->Commit());
}

void validateDpi(double dpi) {
    require(dpi >= 1 && dpi <= 2400, "error.pdf.dpi");
}

PdfHandle newBitmap(const Pdfium& api, int width, int height, int format) {
    validateRaster(width, height);
    PdfHandle bitmap(api.FPDFBitmap_CreateEx(width, height, format, nullptr, 0), api.FPDFBitmap_Destroy);
    require(static_cast<bool>(bitmap), "error.pdf.memory");
    return bitmap;
}

int pauseRender(Pause* pause) noexcept {
    return interrupted(*static_cast<const Control*>(pause->data));
}

PdfHandle renderBitmap(const Pdfium& api, void* page, double dpi, const Control& control) {
    const auto size = pageSize(api, page);
    const auto width = static_cast<int>(std::ceil(size.width * dpi / 72));
    const auto height = static_cast<int>(std::ceil(size.height * dpi / 72));
    auto bitmap = newBitmap(api, width, height, bgrx);
    require(api.FPDFBitmap_FillRect(bitmap.get(), 0, 0, width, height, 0xffffffff), "error.pdf.image");
    Pause pause{1, pauseRender, const_cast<Control*>(&control)};
    const PdfHandle openRender(page, api.FPDF_RenderPage_Close);
    int state = api.FPDF_RenderPageBitmap_Start(bitmap.get(), page, 0, 0, width, height, 0, 0x201, &pause);
    while (state == 1) {
        check(control);
        state = api.FPDF_RenderPage_Continue(page, &pause);
    }
    check(control);
    require(state == 2, "error.pdf.image");
    return bitmap;
}

struct Extractor {
    const Pdfium& api;
    const Imaging& imaging;
    Outputs& outputs;
    const Control& control;
    int image = 0;
    std::size_t objects = 0;

    void visit(void* container, bool form, unsigned depth) {
        require(depth < 32, "error.pdf.limit");
        const int count = form ? api.FPDFFormObj_CountObjects(container) : api.FPDFPage_CountObjects(container);
        require(count >= 0 && static_cast<std::size_t>(count) <= 1'000'000 - objects, "error.pdf.limit");
        objects += static_cast<std::size_t>(count);
        for (int index = 0; index < count; ++index) {
            check(control);
            void* object = form ? api.FPDFFormObj_GetObject(container, static_cast<unsigned long>(index)) :
                api.FPDFPage_GetObject(container, index);
            require(object != nullptr, "error.pdf.page");
            const int type = api.FPDFPageObj_GetType(object);
            if (type == 3) extract(object);
            if (type == 5) visit(object, true, depth + 1);
        }
    }

    void extract(void* object) {
        unsigned width = 0, height = 0;
        require(api.FPDFImageObj_GetImagePixelSize(object, &width, &height), "error.pdf.image");
        require(width <= maxSide && height <= maxSide, "error.pdf.raster_limit");
        validateRaster(static_cast<int>(width), static_cast<int>(height));
        PdfHandle bitmap(api.FPDFImageObj_GetBitmap(object), api.FPDFBitmap_Destroy);
        require(static_cast<bool>(bitmap), "error.pdf.image");
        const auto path = outputs.add(numbered(L"image", ++image, L".png"));
        encode(imaging, pixels(api, bitmap.get()), path, ImageFormat::Png, 96, 1, control);
        outputs.account(path);
    }
};

struct Picture {
    WinHandle file;
    ComPtr<IWICBitmapFrameDecode> frame;
    int width = 0;
    int height = 0;
    int orientation = 1;
    UINT frames = 1;
    bool jpeg = false;

    int shownWidth() const { return orientation > 4 ? height : width; }
    int shownHeight() const { return orientation > 4 ? width : height; }
};

int orientationOf(IWICBitmapFrameDecode* frame) {
    ComPtr<IWICMetadataQueryReader> metadata;
    if (FAILED(frame->GetMetadataQueryReader(&metadata))) return 1;
    PROPVARIANT value;
    PropVariantInit(&value);
    int number = 1;
    if (SUCCEEDED(metadata->GetMetadataByName(L"System.Photo.Orientation", &value)) && value.vt == VT_UI2) number = value.uiVal;
    PropVariantClear(&value);
    return number >= 1 && number <= 8 ? number : 1;
}

Picture decode(const Imaging& imaging, const Path& input, UINT index) {
    Picture picture;
    picture.file = openInput(input);
    ComPtr<IWICBitmapDecoder> decoder;
    imageResult(imaging->CreateDecoderFromFileHandle(reinterpret_cast<ULONG_PTR>(picture.file.get()), nullptr,
        WICDecodeMetadataCacheOnDemand, &decoder));
    GUID container{};
    imageResult(decoder->GetContainerFormat(&container));
    if (container == GUID_ContainerFormatTiff) imageResult(decoder->GetFrameCount(&picture.frames));
    imageResult(decoder->GetFrame(index, &picture.frame));
    WICPixelFormatGUID format{};
    imageResult(picture.frame->GetPixelFormat(&format));
    picture.jpeg = container == GUID_ContainerFormatJpeg && (format == GUID_WICPixelFormat24bppBGR || format == GUID_WICPixelFormat8bppGray);
    picture.orientation = orientationOf(picture.frame.Get());
    UINT width = 0, height = 0;
    imageResult(picture.frame->GetSize(&width, &height));
    require(width <= maxSide && height <= maxSide, "error.pdf.raster_limit");
    picture.width = static_cast<int>(width);
    picture.height = static_cast<int>(height);
    validateRaster(picture.width, picture.height);
    return picture;
}

PageSize picturePageSize(const Picture& picture, const PictureOptions& options) {
    switch (options.size) {
    case PictureOptions::Size::A4: return {595.28, 841.89};
    case PictureOptions::Size::Letter: return {612, 792};
    case PictureOptions::Size::Custom: return options.custom;
    case PictureOptions::Size::Image: return {picture.shownWidth() * 72 / options.dpi + 2 * options.margin,
        picture.shownHeight() * 72 / options.dpi + 2 * options.margin};
    }
    fail("error.pdf.page_size");
}

void fillImage(const Imaging& imaging, const Pdfium& api, void* object, const Picture& picture, const Control& control) {
    auto bitmap = newBitmap(api, picture.width, picture.height, bgra);
    auto raster = pixels(api, bitmap.get());
    ComPtr<IWICFormatConverter> converted;
    imageResult(imaging->CreateFormatConverter(&converted));
    imageResult(converted->Initialize(picture.frame.Get(), GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone,
        nullptr, 0, WICBitmapPaletteTypeCustom));
    for (int row = 0; row < picture.height; row += 128) {
        check(control);
        const int rows = std::min(128, picture.height - row);
        const WICRect area{0, row, picture.width, rows};
        imageResult(converted->CopyPixels(&area, raster.stride, raster.stride * static_cast<UINT>(rows),
            raster.data + raster.stride * static_cast<UINT>(row)));
    }
    require(api.FPDFImageObj_SetBitmap(nullptr, 0, object, bitmap.get()), "error.pdf.image");
}

void placePicture(const Pdfium& api, void* object, int orientation, double w, double h, double x, double y) {
    const auto put = [&](double a, double b, double c, double d, double e, double f) {
        api.FPDFPageObj_Transform(object, a, b, c, d, e + x, f + y);
    };
    switch (orientation) {
    case 2: return put(-w, 0, 0, h, w, 0);
    case 3: return put(-w, 0, 0, -h, w, h);
    case 4: return put(w, 0, 0, -h, 0, h);
    case 5: return put(0, -h, -w, 0, w, h);
    case 6: return put(0, -h, w, 0, 0, h);
    case 7: return put(0, h, w, 0, 0, 0);
    case 8: return put(0, h, -w, 0, w, 0);
    default: return put(w, 0, 0, h, 0, 0);
    }
}

void addPicture(const Imaging& imaging, const Pdfium& api, void* doc, const Path& source, const Picture& picture, int index,
    const PictureOptions& options, const Control& control) {
    const auto size = picturePageSize(picture, options);
    validateSize(size);
    const double scale = std::min((size.width - 2 * options.margin) / picture.shownWidth(),
        (size.height - 2 * options.margin) / picture.shownHeight());
    require(scale > 0, "error.pdf.page_size");
    const double width = picture.shownWidth() * scale, height = picture.shownHeight() * scale;

    PdfHandle page(api.FPDFPage_New(doc, index, size.width, size.height), api.FPDF_ClosePage);
    PdfHandle object(api.FPDFPageObj_NewImageObj(doc), api.FPDFPageObj_Destroy);
    require(page && object, "error.pdf.edit");
    bool embedded = false;
    if (picture.jpeg) {
        PdfInput file(source, control);
        embedded = api.FPDFImageObj_LoadJpegFileInline(nullptr, 0, object.get(), &file) != 0;
    }
    if (!embedded) fillImage(imaging, api, object.get(), picture, control);
    placePicture(api, object.get(), picture.orientation, width, height, (size.width - width) / 2, (size.height - height) / 2);
    api.FPDFPage_InsertObject(page.get(), object.release());
    require(api.FPDFPage_GenerateContent(page.get()), "error.pdf.edit");
}

}

Files render(const Engines& engines, const Source& source, const Path& outputDirectory, const RenderOptions& options,
    const Control& control) noexcept {
    return guarded<Paths>(control, [&](Files& result) {
        validateDpi(options.dpi);
        require(options.format == ImageFormat::Png || options.format == ImageFormat::Jpeg, "error.pdf.image");
        require(options.jpegQuality >= 0 && options.jpegQuality <= 1, "error.pdf.quality");
        Pdfium api(engines.pdfium, control);
        const Document doc(api, source, control);
        const auto pages = selectPages(doc.count(), options.pages);
        const Imaging imaging;
        Outputs outputs(outputDirectory);
        for (std::size_t index = 0; index < pages.size(); ++index) {
            report(control, "notice.pdf.rendering", index, pages.size());
            const auto page = loadPage(api, doc.get(), pages[index]);
            const auto bitmap = renderBitmap(api, page.get(), options.dpi, control);
            const auto path = outputs.add(numbered(L"page", pages[index] + 1,
                options.format == ImageFormat::Jpeg ? L".jpg" : L".png"));
            encode(imaging, pixels(api, bitmap.get()), path, options.format, options.dpi, options.jpegQuality, control);
            outputs.account(path);
        }
        report(control, "notice.pdf.rendering", pages.size(), pages.size());
        result.value = outputs.commit(control);
    });
}

Files extractImages(const Engines& engines, const Source& source, const Path& outputDirectory, std::span<const Range> ranges,
    const Control& control) noexcept {
    return guarded<Paths>(control, [&](Files& result) {
        Pdfium api(engines.pdfium, control);
        const Document doc(api, source, control);
        const auto pages = selectPages(doc.count(), ranges);
        const Imaging imaging;
        Outputs outputs(outputDirectory);
        Extractor extractor{api, imaging, outputs, control};
        for (std::size_t index = 0; index < pages.size(); ++index) {
            report(control, "notice.pdf.extracting", index, pages.size());
            const auto page = loadPage(api, doc.get(), pages[index]);
            extractor.visit(page.get(), false, 0);
        }
        if (!extractor.image) result.notices.push_back("notice.pdf.no_images");
        report(control, "notice.pdf.extracting", pages.size(), pages.size());
        result.value = outputs.commit(control);
    });
}

Files picturesToPdf(const Engines& engines, std::span<const Path> pictures, const Path& output, const PictureOptions& options,
    const Control& control) noexcept {
    return guarded<Paths>(control, [&](Files& result) {
        require(!pictures.empty() && pictures.size() <= maxPages, "error.pdf.limit");
        validateDpi(options.dpi);
        require(options.margin >= 0 && options.margin <= maxPoints / 2, "error.pdf.page_size");
        Pdfium api(engines.pdfium, control);
        const auto doc = newDocument(api);
        const Imaging imaging;
        Outputs outputs(output.parent_path());
        const auto target = outputs.add(output.filename());
        constexpr std::uint64_t rawPixels = 512ull << 20;
        std::uint64_t totalPixels = 0;
        int page = 0;
        for (std::size_t index = 0; index < pictures.size(); ++index) {
            report(control, "notice.pdf.editing", index, pictures.size());
            UINT frames = 1;
            for (UINT frame = 0; frame < frames; ++frame) {
                check(control);
                const auto picture = decode(imaging, pictures[index], frame);
                frames = picture.frames;
                if (!picture.jpeg) totalPixels += static_cast<std::uint64_t>(picture.width) * static_cast<std::uint64_t>(picture.height);
                require(totalPixels <= rawPixels && page < maxPages, "error.pdf.limit");
                addPicture(imaging, api, doc.get(), pictures[index], picture, page++, options, control);
            }
        }
        save(api, doc.get(), target, control);
        report(control, "notice.pdf.editing", pictures.size(), pictures.size());
        result.value = outputs.commit(control);
    });
}

}

