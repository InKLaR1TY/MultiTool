#pragma once

#include "geometry.h"

#include <d2d1.h>
#include <dwrite.h>
#include <wrl/client.h>

#include <filesystem>
#include <functional>
#include <map>
#include <span>

namespace mt {

struct TextStyle {
    float size = 14;
    float line = 20;
    bool strong = false, mono = false;
    DWRITE_TEXT_ALIGNMENT align = DWRITE_TEXT_ALIGNMENT_LEADING;
    int lines = 1;
};

struct TextMark { unsigned first, length; uint32_t color; bool strong = false; };

class Canvas {
public:
    Canvas();
    ~Canvas();
    Canvas(const Canvas&) = delete;
    Canvas& operator=(const Canvas&) = delete;

    void paint(PointF size, float scale, float fontSize, const std::function<void()>& draw);
    void begin(PointF size, float scale, float fontSize);
    bool finish();
    void expireTarget() { expired_ = true; }
    void png(const std::filesystem::path& path);
    void fill(RectF, uint32_t, float radius = 0);
    void border(RectF, uint32_t, float radius = 0);
    void disc(PointF center, float radius, uint32_t fill, uint32_t outline);
    void sector(PointF center, const Sector&, uint32_t color);
    void arc(PointF center, float radius, float start, float sweep, uint32_t color, float width = 0);
    void icon(std::string_view id, PointF origin, float size, uint32_t color);
    void text(std::wstring_view, RectF, TextStyle, uint32_t, const std::vector<TextMark>& = {});
    PointF measure(std::wstring_view, TextStyle, float width = 4000);
    bool complete(std::wstring_view, TextStyle, float width);
    void transform(float zoom, PointF center, PointF offset = {});
    void opacity(float value) { opacity_ = value; }
    HDC dc() const { return dc_; }
    SIZE size() const { return pixels_; }
    std::size_t iconCount() const { return icons_.size(); }
    std::wstring_view font(bool mono = false) const { return mono ? mono_ : font_; }
    std::span<std::uint8_t> pixels() const;

    bool nativeFrame = false;

private:
    template<typename T> using Com = Microsoft::WRL::ComPtr<T>;
    Com<IDWriteTextLayout> layout(std::wstring_view, float width, float height, TextStyle);
    Com<ID2D1PathGeometry> ring(PointF center, float inside, float outside, float start, float sweep,
        bool gap);
    ID2D1SolidColorBrush* brush(uint32_t color);
    D2D1_RECT_F snap(RectF rect) const;
    void resize(SIZE pixels);
    void createTarget();
    void dropTarget();

    Com<ID2D1Factory> factory_;
    Com<ID2D1DCRenderTarget> target_;
    Com<ID2D1StrokeStyle> stroke_;
    Com<IDWriteFactory> write_;
    std::map<uint32_t, Com<ID2D1SolidColorBrush>> brushes_;
    std::map<std::string, Com<ID2D1PathGeometry>, std::less<>> icons_;
    std::wstring font_, mono_;
    HDC dc_ = nullptr;
    HBITMAP bitmap_ = nullptr;
    HGDIOBJ original_ = nullptr;
    void* data_ = nullptr;
    SIZE pixels_{};
    bool expired_ = false;
    float scale_ = 1, fontScale_ = 1, opacity_ = 1;
};

}

