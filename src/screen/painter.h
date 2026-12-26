#pragma once

#include "shapes.h"

#include <d2d1.h>
#include <dwrite.h>
#include <wrl/client.h>

#include <map>

namespace mt::screen {

class Painter {
public:
    Painter();
    ID2D1Factory* factory() const { return factory_.Get(); }
    void attach(ID2D1RenderTarget* target);
    ID2D1RenderTarget* target() const { return target_; }
    Microsoft::WRL::ComPtr<ID2D1Bitmap> bitmap(const Image& image);
    ID2D1SolidColorBrush* brush(std::uint32_t color, float opacity = 1);
    void fill(D2D1_RECT_F area, std::uint32_t color, float opacity = 1, float radius = 0);
    void frame(D2D1_RECT_F area, std::uint32_t color, float width = 1, float radius = 0, bool dashed = false);
    void line(D2D1_POINT_2F from, D2D1_POINT_2F to, std::uint32_t color, float width);
    void icon(std::string_view id, D2D1_POINT_2F origin, float size, std::uint32_t color);
    void text(std::wstring_view value, D2D1_RECT_F area, float size, std::uint32_t color, bool centered = false, bool strong = false);
    void paragraph(std::wstring_view value, D2D1_RECT_F area, float size, std::uint32_t color);
    D2D1_SIZE_F measure(std::wstring_view value, float size, bool strong = false);
    void shape(const Shape& shape);
    D2D1_POINT_2F caret(const Shape& shape);

private:
    Microsoft::WRL::ComPtr<IDWriteTextLayout> layout(std::wstring_view value, float size, bool strong, float width = 8000);
    void stroke(const std::vector<D2D1_POINT_2F>& points, std::uint32_t color, float width, float opacity);
    Microsoft::WRL::ComPtr<ID2D1Factory> factory_;
    Microsoft::WRL::ComPtr<IDWriteFactory> write_;
    Microsoft::WRL::ComPtr<ID2D1StrokeStyle> round_, dash_;
    std::map<std::string, Microsoft::WRL::ComPtr<ID2D1PathGeometry>, std::less<>> icons_;
    ID2D1RenderTarget* target_ = nullptr;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brush_;
};

float textSize(const Shape& shape);
int hidingBlock(const Shape& shape);
Image render(const Image& source, RECT area, const std::vector<Shape>& shapes, D2D1_POINT_2F origin);

}
