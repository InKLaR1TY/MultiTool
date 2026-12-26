#pragma once

#include "surface.h"

namespace mt::screenapp {

class Pin : public Surface {
public:
    Pin(const Theme& theme, screen::Image image, POINT place, std::function<void(HWND, const screen::Image&)> save);
    void run();

protected:
    void draw(screen::Painter& painter) override;
    void lost() override { bitmap_.Reset(); }
    LRESULT message(UINT message, WPARAM wParam, LPARAM lParam) override;

private:
    int wheel_ = 0;
    void zoom(int steps, POINT around);
    void fade(int steps);
    void menu(POINT point);
    void close() { PostQuitMessage(0); }
    Theme theme_;
    screen::Image image_;
    std::function<void(HWND, const screen::Image&)> save_;
    Microsoft::WRL::ComPtr<ID2D1Bitmap> bitmap_;
    float scale_ = 1;
    int opacity_ = 255;
};

}
