#pragma once

#include "window.h"

#include "shared/actions.h"

#include <array>

namespace mt::palette {

struct AskEvents {
    std::function<void(std::string)> accepted;
    std::function<void()> closed;
};

class AskWindow final : public Window {
public:
    AskWindow(Canvas& canvas, const Theme& theme, AskEvents events);
    ~AskWindow() override;
    void open(AskView view, bool secret, POINT anchor);

private:
    LRESULT message(UINT message, WPARAM wParam, LPARAM lParam) override;
    void render();
    void layout();
    void moveFocus(bool backwards);
    void accept();
    bool key(int id, UINT message, WPARAM wParam);
    HWND createButton(int id, const std::wstring& name);
    RECT pixels(RectF rect) const;

    Canvas& canvas_;
    Theme theme_;
    AskEvents events_;
    AskView view_;
    Screen screen_;
    HWND edit_ = nullptr;
    std::array<HWND, 4> buttons_{};
    EditHooks editHooks_;
    std::array<EditHooks, 4> buttonHooks_;
    HFONT font_ = nullptr;
    Brush field_;
    bool opened_ = false;
};

}
