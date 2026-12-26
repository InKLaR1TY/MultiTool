#pragma once

#include "screen/view.h"
#include "surface.h"

namespace mt::screenapp {

class Overlay : public Surface {
public:
    Overlay(screen::View& view, RECT desktop);
    screen::Outcome run();
    void hide() { ShowWindow(handle(), SW_HIDE); }

protected:
    void draw(screen::Painter& painter) override { view_.draw(painter); }
    void lost() override { view_.release(); }
    LRESULT message(UINT message, WPARAM wParam, LPARAM lParam) override;

private:
    screen::View& view_;
    bool shown_ = false;
    int wheel_ = 0;
};

}
