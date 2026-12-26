#include "canvas.h"

#include "icons.h"
#include "shared/paths.h"

#include <wincodec.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <numbers>
#include <stdexcept>

namespace mt {
namespace {

void require(HRESULT result, const char* operation) {
    if (SUCCEEDED(result)) return;
    char code[16]{};
    std::snprintf(code, sizeof(code), "0x%08lX", static_cast<unsigned long>(result));
    throw std::runtime_error(std::string(operation) + ": " + code);
}

struct LostTarget : std::runtime_error {
    LostTarget() : std::runtime_error("D2DERR_RECREATE_TARGET") {}
};

constexpr int paintAttempts = 3;

D2D1_POINT_2F onArc(PointF center, float radius, float angle) {
    const auto p = polar(radius, angle);
    return {center.x + p.x, center.y + p.y};
}

void arcPart(ID2D1GeometrySink& sink, D2D1_POINT_2F end, float radius, float sweep) {
    sink.AddArc({end, {radius, radius}, 0,
        sweep > 0 ? D2D1_SWEEP_DIRECTION_CLOCKWISE : D2D1_SWEEP_DIRECTION_COUNTER_CLOCKWISE,
        std::abs(sweep) > 180 ? D2D1_ARC_SIZE_LARGE : D2D1_ARC_SIZE_SMALL});
}

void arcTo(ID2D1GeometrySink& sink, PointF center, float radius, float start, float sweep) {
    if (std::abs(sweep) >= 359.99f) {
        arcPart(sink, onArc(center, radius, start + sweep / 2), radius, sweep / 2);
        arcPart(sink, onArc(center, radius, start + sweep), radius, sweep / 2);
    } else {
        arcPart(sink, onArc(center, radius, start + sweep), radius, sweep);
    }
}

float inset(float radius) {
    return std::asin(1 / radius) * 180 / std::numbers::pi_v<float>;
}

}

Canvas::Canvas() {
    require(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, factory_.GetAddressOf()), "D2D1CreateFactory");
    require(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
        reinterpret_cast<IUnknown**>(write_.GetAddressOf())), "DWriteCreateFactory");
    Com<IDWriteFontCollection> fonts;
    require(write_->GetSystemFontCollection(&fonts), "GetSystemFontCollection");
    const auto choose = [&](const wchar_t* name, const wchar_t* fallback) {
        UINT32 index{};
        BOOL exists{};
        require(fonts->FindFamilyName(name, &index, &exists), "FindFamilyName");
        return exists ? name : fallback;
    };
    font_ = choose(L"Segoe UI Variable Text", L"Segoe UI");
    mono_ = choose(L"Cascadia Mono", L"Consolas");
    require(factory_->CreateStrokeStyle(D2D1::StrokeStyleProperties(D2D1_CAP_STYLE_ROUND,
        D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_LINE_JOIN_ROUND), nullptr, 0, &stroke_),
        "CreateStrokeStyle");
    const auto iconFile = readFile(assetsDir() / L"icons" / L"icons.json");
    const auto values = iconFile ? parseJson(*iconFile) : std::nullopt;
    if (!values || !values->isObject()) throw std::runtime_error("assets/icons/icons.json");
    for (const auto& [id, value] : values->asObject()) {
        Com<ID2D1PathGeometry> path;
        Com<ID2D1GeometrySink> sink;
        require(factory_->CreatePathGeometry(&path), "CreatePathGeometry");
        require(path->Open(&sink), "Open icon geometry");
        if (!parseIconPath(value.asString(), *sink.Get())) throw std::runtime_error("SVG path: " + id);
        require(sink->Close(), "Close icon geometry");
        icons_.emplace(id, std::move(path));
    }
    createTarget();
    dc_ = CreateCompatibleDC(nullptr);
    if (!dc_) throw std::runtime_error("CreateCompatibleDC");
}

void Canvas::createTarget() {
    const auto properties = D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_SOFTWARE,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
    require(factory_->CreateDCRenderTarget(&properties, &target_), "CreateDCRenderTarget");
}

void Canvas::dropTarget() {
    brushes_.clear();
    target_.Reset();
    expired_ = false;
}

void Canvas::paint(PointF size, float scale, float fontSize, const std::function<void()>& draw) {
    for (int attempt = 1;; ++attempt) {
        bool complete = false;
        begin(size, scale, fontSize);
        try {
            draw();
            complete = finish();
        } catch (const LostTarget&) {
            target_->EndDraw();
            dropTarget();
        }
        if (complete) return;
        if (attempt == paintAttempts) throw LostTarget();
    }
}

Canvas::~Canvas() {
    if (original_) SelectObject(dc_, original_);
    if (bitmap_) DeleteObject(bitmap_);
    if (dc_) DeleteDC(dc_);
}

void Canvas::resize(SIZE pixels) {
    if (pixels.cx == pixels_.cx && pixels.cy == pixels_.cy) return;
    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = pixels.cx;
    info.bmiHeader.biHeight = -pixels.cy;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;
    void* data{};
    auto bitmap = CreateDIBSection(dc_, &info, DIB_RGB_COLORS, &data, nullptr, 0);
    if (!bitmap) throw std::runtime_error("CreateDIBSection");
    auto previous = SelectObject(dc_, bitmap);
    if (bitmap_) DeleteObject(bitmap_);
    else original_ = previous;
    bitmap_ = bitmap;
    data_ = data;
    pixels_ = pixels;
}

void Canvas::begin(PointF size, float scale, float fontSize) {
    scale_ = scale;
    fontScale_ = fontSize / 14;
    opacity_ = 1;
    resize({std::lround(size.x * scale), std::lround(size.y * scale)});
    const RECT rect{0, 0, pixels_.cx, pixels_.cy};
    if (!target_) createTarget();
    auto bound = target_->BindDC(dc_, &rect);
    if (bound == D2DERR_RECREATE_TARGET) {
        dropTarget();
        createTarget();
        bound = target_->BindDC(dc_, &rect);
    }
    require(bound, "BindDC");
    target_->SetDpi(96 * scale, 96 * scale);
    target_->BeginDraw();
    target_->SetTransform(D2D1::Matrix3x2F::Identity());
    target_->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
    target_->Clear(D2D1::ColorF(0, 0));
}

bool Canvas::finish() {
    const auto status = target_->EndDraw();
    if (expired_ || status == D2DERR_RECREATE_TARGET) {
        dropTarget();
        return false;
    }
    require(status, "EndDraw");
    GdiFlush();
    return true;
}

void Canvas::png(const std::filesystem::path& path) {
    Com<IWICImagingFactory> wic;
    require(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
        IID_PPV_ARGS(&wic)), "WIC factory");
    Com<IWICBitmap> bitmap;
    const auto width = static_cast<UINT>(pixels_.cx);
    const auto height = static_cast<UINT>(pixels_.cy);
    require(wic->CreateBitmapFromMemory(width, height, GUID_WICPixelFormat32bppPBGRA, width * 4,
        width * height * 4, static_cast<BYTE*>(data_), &bitmap), "WIC bitmap");
    Com<IWICStream> stream;
    require(wic->CreateStream(&stream), "WIC stream");
    require(stream->InitializeFromFilename(path.c_str(), GENERIC_WRITE), "WIC output");
    Com<IWICBitmapEncoder> encoder;
    require(wic->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder), "WIC PNG encoder");
    require(encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache), "Initialize PNG");
    Com<IWICBitmapFrameEncode> frame;
    require(encoder->CreateNewFrame(&frame, nullptr), "Create PNG frame");
    require(frame->Initialize(nullptr), "Initialize PNG frame");
    require(frame->SetSize(width, height), "Set PNG size");
    require(frame->SetResolution(96 * scale_, 96 * scale_), "Set PNG DPI");
    auto format = GUID_WICPixelFormat32bppBGRA;
    require(frame->SetPixelFormat(&format), "Set PNG format");
    require(frame->WriteSource(bitmap.Get(), nullptr), "Write PNG");
    require(frame->Commit(), "Commit PNG frame");
    require(encoder->Commit(), "Commit PNG");
}

std::span<std::uint8_t> Canvas::pixels() const {
    return {static_cast<std::uint8_t*>(data_), static_cast<std::size_t>(pixels_.cx) * static_cast<std::size_t>(pixels_.cy) * 4};
}

D2D1_RECT_F Canvas::snap(RectF rect) const {
    const auto pixel = [&](float dip) { return std::round(dip * scale_) / scale_; };
    return {pixel(rect.left), pixel(rect.top), pixel(rect.right), pixel(rect.bottom)};
}

ID2D1SolidColorBrush* Canvas::brush(uint32_t color) {
    auto& entry = brushes_[color];
    if (!entry) {
        const auto status = target_->CreateSolidColorBrush(D2D1::ColorF(color), &entry);
        if (status == D2DERR_RECREATE_TARGET) throw LostTarget();
        require(status, "Create brush");
    }
    entry->SetOpacity(opacity_);
    return entry.Get();
}

void Canvas::fill(RectF rect, uint32_t color, float radius) {
    const auto shape = snap(rect);
    if (radius > 0) target_->FillRoundedRectangle(D2D1::RoundedRect(shape, radius, radius), brush(color));
    else target_->FillRectangle(shape, brush(color));
}

void Canvas::border(RectF rect, uint32_t color, float radius) {
    auto shape = snap(rect);
    const float width = (scale_ >= 1.75f ? 2.0f : 1.0f) / scale_;
    shape.left += width / 2;
    shape.right -= width / 2;
    shape.top += width / 2;
    shape.bottom -= width / 2;
    if (radius > 0) target_->DrawRoundedRectangle(D2D1::RoundedRect(shape, radius, radius), brush(color), width);
    else target_->DrawRectangle(shape, brush(color), width);
}

void Canvas::disc(PointF center, float radius, uint32_t color, uint32_t outline) {
    auto ellipse = D2D1::Ellipse({center.x, center.y}, radius, radius);
    target_->FillEllipse(ellipse, brush(color));
    const float width = (scale_ >= 1.75f ? 2.0f : 1.0f) / scale_;
    ellipse.radiusX -= width / 2;
    ellipse.radiusY -= width / 2;
    target_->DrawEllipse(ellipse, brush(outline), width);
}

Canvas::Com<ID2D1PathGeometry> Canvas::ring(PointF center, float inside, float outside, float start,
    float sweep, bool gap) {
    Com<ID2D1PathGeometry> path;
    Com<ID2D1GeometrySink> sink;
    require(factory_->CreatePathGeometry(&path), "Create sector");
    require(path->Open(&sink), "Open sector");
    const float outerInset = gap ? inset(outside) : 0;
    const float innerInset = gap ? inset(inside) : 0;
    sink->BeginFigure(onArc(center, outside, start + outerInset), D2D1_FIGURE_BEGIN_FILLED);
    arcTo(*sink.Get(), center, outside, start + outerInset, sweep - 2 * outerInset);
    sink->AddLine(onArc(center, inside, start + sweep - innerInset));
    arcTo(*sink.Get(), center, inside, start + sweep - innerInset, 2 * innerInset - sweep);
    sink->EndFigure(D2D1_FIGURE_END_CLOSED);
    require(sink->Close(), "Close sector");
    return path;
}

void Canvas::sector(PointF center, const Sector& value, uint32_t color) {
    target_->FillGeometry(ring(center, value.inner, value.outer, value.start, value.sweep,
        value.sweep < 360).Get(), brush(color));
}

void Canvas::arc(PointF center, float radius, float start, float sweep, uint32_t color, float width) {
    Com<ID2D1PathGeometry> path;
    Com<ID2D1GeometrySink> sink;
    require(factory_->CreatePathGeometry(&path), "Create arc");
    require(path->Open(&sink), "Open arc");
    sink->BeginFigure(onArc(center, radius, start), D2D1_FIGURE_BEGIN_HOLLOW);
    arcTo(*sink.Get(), center, radius, start, sweep);
    sink->EndFigure(D2D1_FIGURE_END_OPEN);
    require(sink->Close(), "Close arc");
    if (width == 0) width = (scale_ >= 1.75f ? 2.0f : 1.0f) / scale_;
    target_->DrawGeometry(path.Get(), brush(color), width);
}

void Canvas::icon(std::string_view id, PointF origin, float size, uint32_t color) {
    const auto found = icons_.find(id);
    if (found == icons_.end()) return;
    D2D1_MATRIX_3X2_F saved;
    target_->GetTransform(&saved);
    const float ratio = size / 24;
    const auto x = std::round(origin.x * scale_) / scale_;
    const auto y = std::round(origin.y * scale_) / scale_;
    const D2D1::Matrix3x2F combined(saved._11, saved._12, saved._21, saved._22, saved._31, saved._32);
    target_->SetTransform(D2D1::Matrix3x2F::Scale(ratio, ratio) *
        D2D1::Matrix3x2F::Translation(x, y) * combined);
    target_->DrawGeometry(found->second.Get(), brush(color), size >= 20 ? 1.75f : 2.0f, stroke_.Get());
    target_->SetTransform(saved);
}

Canvas::Com<IDWriteTextLayout> Canvas::layout(std::wstring_view value, float width, float height,
    TextStyle style) {
    Com<IDWriteTextFormat> format;
    const auto& family = style.mono ? mono_ : font_;
    const float fontSize = std::round(style.size * fontScale_ * 2) / 2;
    require(write_->CreateTextFormat(family.c_str(), nullptr,
        style.strong ? DWRITE_FONT_WEIGHT_SEMI_BOLD : DWRITE_FONT_WEIGHT_NORMAL,
        DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, fontSize, L"", &format), "Create text format");
    format->SetTextAlignment(style.align);
    format->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    format->SetWordWrapping(style.lines == 1 ? DWRITE_WORD_WRAPPING_NO_WRAP : DWRITE_WORD_WRAPPING_WRAP);
    format->SetLineSpacing(DWRITE_LINE_SPACING_METHOD_UNIFORM, style.line, style.line * 0.78f);
    DWRITE_TRIMMING trim{DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
    Com<IDWriteInlineObject> ellipsis;
    require(write_->CreateEllipsisTrimmingSign(format.Get(), &ellipsis), "Create ellipsis");
    format->SetTrimming(&trim, ellipsis.Get());
    Com<IDWriteTextLayout> result;
    require(write_->CreateTextLayout(value.data(), static_cast<UINT32>(value.size()), format.Get(),
        std::max(1.0f, width), std::max(1.0f, height), &result), "Create text layout");
    Com<IDWriteTypography> typography;
    require(write_->CreateTypography(&typography), "Create typography");
    typography->AddFontFeature({DWRITE_FONT_FEATURE_TAG_TABULAR_FIGURES, 1});
    result->SetTypography(typography.Get(), {0, static_cast<UINT32>(value.size())});
    return result;
}

void Canvas::text(std::wstring_view value, RectF box, TextStyle style, uint32_t color,
    const std::vector<TextMark>& marks) {
    if (value.empty() || box.right <= box.left || box.bottom <= box.top) return;
    const auto rect = snap(box);
    const float height = std::max(rect.bottom - rect.top, std::round((box.bottom - box.top) / style.line) * style.line);
    const float top = rect.top - (height - rect.bottom + rect.top) / 2;
    const auto valueLayout = layout(value, rect.right - rect.left, height, style);
    for (const auto& mark : marks) {
        const DWRITE_TEXT_RANGE range{mark.first, mark.length};
        valueLayout->SetDrawingEffect(brush(mark.color), range);
        if (mark.strong) valueLayout->SetFontWeight(DWRITE_FONT_WEIGHT_SEMI_BOLD, range);
    }
    target_->DrawTextLayout({rect.left, top}, valueLayout.Get(), brush(color), D2D1_DRAW_TEXT_OPTIONS_CLIP);
}

PointF Canvas::measure(std::wstring_view value, TextStyle style, float width) {
    if (value.empty()) return {};
    const auto valueLayout = layout(value, width, style.line * static_cast<float>(style.lines), style);
    DWRITE_TEXT_METRICS metrics{};
    require(valueLayout->GetMetrics(&metrics), "Measure text");
    return {std::ceil(metrics.width), metrics.height};
}

bool Canvas::complete(std::wstring_view value, TextStyle style, float width) {
    const auto valueLayout = layout(value, width, style.line * static_cast<float>(style.lines), style);
    UINT32 count = 0;
    valueLayout->GetLineMetrics(nullptr, 0, &count);
    std::vector<DWRITE_LINE_METRICS> lines(count);
    require(valueLayout->GetLineMetrics(lines.data(), count, &count), "Measure lines");
    if (count > static_cast<UINT32>(style.lines)) return false;
    std::size_t end = 0;
    for (const auto& line : lines) {
        end += line.length;
        if (line.isTrimmed) return false;
        if (end < value.size() && !line.trailingWhitespaceLength && value[end - 1] != L'-') return false;
    }
    return true;
}

void Canvas::transform(float zoom, PointF center, PointF offset) {
    target_->SetTransform(D2D1::Matrix3x2F::Scale(zoom, zoom, {center.x, center.y}) *
        D2D1::Matrix3x2F::Translation(offset.x, offset.y));
}

}

