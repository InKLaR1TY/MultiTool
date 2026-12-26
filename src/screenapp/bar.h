#pragma once

#include "surface.h"

namespace mt::screenapp {

class Bar : public Surface {
public:
    enum class Choice { None, Stop, Cancel };
    Bar(const Theme& theme, RECT near_, bool buttons, bool record);
    void show(std::wstring text);
    Choice choice() const { return choice_; }

protected:
    void draw(screen::Painter& painter) override;
    LRESULT message(UINT message, WPARAM wParam, LPARAM lParam) override;

private:
    D2D1_RECT_F button(int index) const;
    int at(LPARAM lParam) const;
    Theme theme_;
    RECT near_;
    std::wstring text_;
    float scale_ = 1;
    float width_ = 0;
    int hovered_ = -1;
    bool buttons_, record_;
    Choice choice_ = Choice::None;
};

class Frame : public Surface {
public:
    Frame(const Theme& theme, RECT area);

protected:
    void draw(screen::Painter& painter) override;

private:
    std::uint32_t color_;
};

}
