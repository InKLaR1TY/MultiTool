#pragma once

#include "image.h"

#include <d2d1.h>

namespace mt::screen {

enum class Tool { Select, Arrow, Line, Box, Ellipse, Pen, Marker, Text, Number, Blur };

struct Shape {
    Tool tool = Tool::Arrow;
    std::vector<D2D1_POINT_2F> points;
    std::uint32_t color = 0xE5484D;
    float width = 4;
    std::wstring text;
    int number = 0;
};

D2D1_RECT_F bounds(const Shape& shape);
bool hits(const Shape& shape, D2D1_POINT_2F point, float slack);
void move(Shape& shape, float dx, float dy);
bool meaningful(const Shape& shape);
D2D1_POINT_2F straighten(D2D1_POINT_2F from, D2D1_POINT_2F to, bool box);

class Drawing {
public:
    const std::vector<Shape>& shapes() const { return shapes_; }
    void add(Shape shape);
    void replace(std::size_t index, Shape shape);
    void remove(std::size_t index);
    void clear();
    bool undo();
    bool redo();
    bool canUndo() const { return !past_.empty(); }
    bool canRedo() const { return !future_.empty(); }
    int nextNumber() const;
    std::optional<std::size_t> hit(D2D1_POINT_2F point, float slack) const;

private:
    void remember();
    std::vector<Shape> shapes_;
    std::vector<std::vector<Shape>> past_, future_;
};

}
