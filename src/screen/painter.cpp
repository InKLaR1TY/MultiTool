#include "painter.h"

#include "shared/json.h"
#include "shared/paths.h"
#include "ui/icons.h"

#include <wincodec.h>

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace mt::screen {
namespace {

using Microsoft::WRL::ComPtr;

void require(HRESULT code, const char* what) {
    if (FAILED(code)) throw std::runtime_error(what);
}

D2D1_COLOR_F colorOf(std::uint32_t color, float opacity) {
    return D2D1::ColorF(color & 0xFFFFFF, opacity);
}

std::uint32_t inkFor(std::uint32_t color) {
    const int light = static_cast<int>(((color >> 16) & 255) * 299 + ((color >> 8) & 255) * 587 + (color & 255) * 114) / 1000;
    return light > 150 ? 0x111111 : 0xFFFFFF;
}

}

int hidingBlock(const Shape& shape) { return static_cast<int>(12 + shape.width * 3); }

float textSize(const Shape& shape) { return 10 + shape.width * 3; }

Painter::Painter() {
    require(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, factory_.GetAddressOf()), "Direct2D");
    require(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), reinterpret_cast<IUnknown**>(write_.GetAddressOf())), "DirectWrite");
    auto style = D2D1::StrokeStyleProperties(D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_LINE_JOIN_ROUND);
    require(factory_->CreateStrokeStyle(style, nullptr, 0, &round_), "Stroke");
    style.dashStyle = D2D1_DASH_STYLE_CUSTOM;
    style.dashCap = style.startCap = style.endCap = D2D1_CAP_STYLE_FLAT;
    constexpr float dashes[]{4, 4};
    require(factory_->CreateStrokeStyle(style, dashes, 2, &dash_), "Stroke");
    const auto source = readFile(assetsDir() / L"icons" / L"icons.json");
    const auto icons = source ? parseJson(*source) : std::nullopt;
    if (!icons) return;
    for (const auto& [id, path] : icons->asObject()) {
        if (!id.starts_with("ui.") && !id.starts_with("screen.") && !id.starts_with("clip.")) continue;
        ComPtr<ID2D1PathGeometry> geometry;
        ComPtr<ID2D1GeometrySink> sink;
        if (SUCCEEDED(factory_->CreatePathGeometry(&geometry)) && SUCCEEDED(geometry->Open(&sink)) &&
            parseIconPath(path.asString(), *sink.Get()) && SUCCEEDED(sink->Close())) icons_.emplace(id, geometry);
    }
}

void Painter::attach(ID2D1RenderTarget* target) {
    target_ = target;
    brush_.Reset();
}

ComPtr<ID2D1Bitmap> Painter::bitmap(const Image& image) {
    ComPtr<ID2D1Bitmap> result;
    if (image.empty()) return result;
    target_->CreateBitmap(D2D1::SizeU(image.width, image.height), image.pixels.data(), image.width * 4,
        D2D1::BitmapProperties(D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE), 96, 96), &result);
    return result;
}

ID2D1SolidColorBrush* Painter::brush(std::uint32_t color, float opacity) {
    if (!brush_) require(target_->CreateSolidColorBrush(colorOf(color, opacity), &brush_), "Brush");
    else brush_->SetColor(colorOf(color, opacity));
    return brush_.Get();
}

void Painter::fill(D2D1_RECT_F area, std::uint32_t color, float opacity, float radius) {
    if (radius > 0) target_->FillRoundedRectangle({area, radius, radius}, brush(color, opacity));
    else target_->FillRectangle(area, brush(color, opacity));
}

void Painter::frame(D2D1_RECT_F area, std::uint32_t color, float width, float radius, bool dashed) {
    const float half = width / 2;
    area = {area.left + half, area.top + half, area.right - half, area.bottom - half};
    const auto style = dashed ? dash_.Get() : nullptr;
    if (radius > 0) target_->DrawRoundedRectangle({area, radius, radius}, brush(color), width, style);
    else target_->DrawRectangle(area, brush(color), width, style);
}

void Painter::line(D2D1_POINT_2F from, D2D1_POINT_2F to, std::uint32_t color, float width) {
    target_->DrawLine(from, to, brush(color), width);
}

void Painter::icon(std::string_view id, D2D1_POINT_2F origin, float size, std::uint32_t color) {
    const auto found = icons_.find(id);
    if (found == icons_.end()) return;
    D2D1_MATRIX_3X2_F saved;
    target_->GetTransform(&saved);
    target_->SetTransform(D2D1::Matrix3x2F::Scale(size / 24, size / 24) * D2D1::Matrix3x2F::Translation(std::round(origin.x), std::round(origin.y)) *
        *D2D1::Matrix3x2F::ReinterpretBaseType(&saved));
    target_->DrawGeometry(found->second.Get(), brush(color), 1.75f, round_.Get());
    target_->SetTransform(saved);
}

ComPtr<IDWriteTextLayout> Painter::layout(std::wstring_view value, float size, bool strong, float width) {
    ComPtr<IDWriteTextFormat> format;
    ComPtr<IDWriteTextLayout> result;
    require(write_->CreateTextFormat(L"Segoe UI", nullptr, strong ? DWRITE_FONT_WEIGHT_SEMI_BOLD : DWRITE_FONT_WEIGHT_NORMAL,
        DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, size, L"", &format), "Text format");
    format->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    require(write_->CreateTextLayout(value.data(), static_cast<UINT32>(value.size()), format.Get(), width, 8000, &result), "Text layout");
    return result;
}

D2D1_SIZE_F Painter::measure(std::wstring_view value, float size, bool strong) {
    DWRITE_TEXT_METRICS metrics{};
    layout(value, size, strong)->GetMetrics(&metrics);
    return {metrics.widthIncludingTrailingWhitespace, metrics.height};
}

void Painter::text(std::wstring_view value, D2D1_RECT_F area, float size, std::uint32_t color, bool centered, bool strong) {
    const auto extent = measure(value, size, strong);
    const float x = centered ? area.left + (area.right - area.left - extent.width) / 2 : area.left;
    const float y = area.top + (area.bottom - area.top - extent.height) / 2;
    target_->DrawTextLayout({std::round(x), std::round(y)}, layout(value, size, strong).Get(), brush(color), D2D1_DRAW_TEXT_OPTIONS_CLIP);
}

void Painter::paragraph(std::wstring_view value, D2D1_RECT_F area, float size, std::uint32_t color) {
    const auto content = layout(value, size, false, std::max(1.f, area.right - area.left));
    content->SetWordWrapping(DWRITE_WORD_WRAPPING_WRAP);
    target_->PushAxisAlignedClip(area, D2D1_ANTIALIAS_MODE_ALIASED);
    target_->DrawTextLayout({area.left, area.top}, content.Get(), brush(color), D2D1_DRAW_TEXT_OPTIONS_CLIP);
    target_->PopAxisAlignedClip();
}

void Painter::stroke(const std::vector<D2D1_POINT_2F>& points, std::uint32_t color, float width, float opacity) {
    if (points.size() < 2) return;
    ComPtr<ID2D1PathGeometry> path;
    ComPtr<ID2D1GeometrySink> sink;
    if (FAILED(factory_->CreatePathGeometry(&path)) || FAILED(path->Open(&sink))) return;
    sink->BeginFigure(points.front(), D2D1_FIGURE_BEGIN_HOLLOW);
    sink->AddLines(points.data() + 1, static_cast<UINT32>(points.size() - 1));
    sink->EndFigure(D2D1_FIGURE_END_OPEN);
    if (SUCCEEDED(sink->Close())) target_->DrawGeometry(path.Get(), brush(color, opacity), width, round_.Get());
}

void Painter::shape(const Shape& shape) {
    if (shape.points.empty()) return;
    const auto box = bounds(shape);
    const auto first = shape.points.front(), last = shape.points.back();
    switch (shape.tool) {
    case Tool::Arrow: {
        const float dx = last.x - first.x, dy = last.y - first.y, length = std::hypot(dx, dy);
        if (length < 1) break;
        const float head = std::min(length, 8 + shape.width * 3), wide = head * 0.45f, ux = dx / length, uy = dy / length;
        const D2D1_POINT_2F base{last.x - ux * head, last.y - uy * head};
        target_->DrawLine(first, {base.x + ux, base.y + uy}, brush(shape.color), shape.width, round_.Get());
        ComPtr<ID2D1PathGeometry> path;
        ComPtr<ID2D1GeometrySink> sink;
        if (FAILED(factory_->CreatePathGeometry(&path)) || FAILED(path->Open(&sink))) break;
        sink->BeginFigure(last, D2D1_FIGURE_BEGIN_FILLED);
        sink->AddLine({base.x - uy * wide, base.y + ux * wide});
        sink->AddLine({base.x + uy * wide, base.y - ux * wide});
        sink->EndFigure(D2D1_FIGURE_END_CLOSED);
        if (SUCCEEDED(sink->Close())) target_->FillGeometry(path.Get(), brush(shape.color));
        break;
    }
    case Tool::Line: target_->DrawLine(first, last, brush(shape.color), shape.width, round_.Get()); break;
    case Tool::Box: target_->DrawRectangle(box, brush(shape.color), shape.width, round_.Get()); break;
    case Tool::Ellipse:
        target_->DrawEllipse({{(box.left + box.right) / 2, (box.top + box.bottom) / 2}, (box.right - box.left) / 2, (box.bottom - box.top) / 2},
            brush(shape.color), shape.width);
        break;
    case Tool::Pen: stroke(shape.points, shape.color, shape.width, 1); break;
    case Tool::Marker: stroke(shape.points, shape.color, shape.width * 4 + 6, 0.4f); break;
    case Tool::Text: target_->DrawTextLayout(first, layout(shape.text, textSize(shape), true).Get(), brush(shape.color)); break;
    case Tool::Number: {
        const float radius = (box.right - box.left) / 2;
        target_->FillEllipse({first, radius, radius}, brush(shape.color));
        text(std::to_wstring(shape.number), box, radius * 1.15f, inkFor(shape.color), true, true);
        break;
    }
    default: break;
    }
}

D2D1_POINT_2F Painter::caret(const Shape& shape) {
    float x = 0, y = 0;
    DWRITE_HIT_TEST_METRICS metrics{};
    layout(shape.text, textSize(shape), true)->HitTestTextPosition(static_cast<UINT32>(shape.text.size()), FALSE, &x, &y, &metrics);
    return {shape.points.front().x + x, shape.points.front().y + y};
}

Image render(const Image& source, RECT area, const std::vector<Shape>& shapes, D2D1_POINT_2F origin) {
    auto image = crop(source, area);
    if (image.empty() || shapes.empty()) return image;
    const float left = static_cast<float>(area.left) - origin.x, top = static_cast<float>(area.top) - origin.y;
    for (const auto& shape : shapes) {
        if (shape.tool != Tool::Blur) continue;
        const auto box = bounds(shape);
        pixelate(image, {static_cast<LONG>(std::floor(box.left - left)), static_cast<LONG>(std::floor(box.top - top)),
            static_cast<LONG>(std::ceil(box.right - left)), static_cast<LONG>(std::ceil(box.bottom - top))}, hidingBlock(shape));
    }
    ComPtr<IWICImagingFactory> wic;
    ComPtr<IWICBitmap> bitmap;
    ComPtr<ID2D1RenderTarget> target;
    require(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic)), "WIC");
    require(wic->CreateBitmap(image.width, image.height, GUID_WICPixelFormat32bppPBGRA, WICBitmapCacheOnLoad, &bitmap), "WIC bitmap");
    Painter painter;
    require(painter.factory()->CreateWicBitmapRenderTarget(bitmap.Get(), D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_DEFAULT,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96, 96), &target), "WIC target");
    painter.attach(target.Get());
    target->BeginDraw();
    target->DrawBitmap(painter.bitmap(image).Get());
    target->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
    target->SetTransform(D2D1::Matrix3x2F::Translation(-left, -top));
    for (const auto& shape : shapes) painter.shape(shape);
    require(target->EndDraw(), "Render");
    Image result(image.width, image.height);
    require(bitmap->CopyPixels(nullptr, result.width * 4, static_cast<UINT>(result.pixels.size() * 4), reinterpret_cast<BYTE*>(result.pixels.data())), "Copy");
    for (auto& color : result.pixels) color |= 0xFF000000u;
    return result;
}

}
