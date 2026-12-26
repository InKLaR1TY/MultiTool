#pragma once

#include "model.h"
#include "window.h"

#include <array>

namespace mt::palette {

struct ResultRequest {
    std::string action, text, errorKey, errorDetail, input;
    std::wstring notice;
    bool manual = false;
};

struct ResultEvents {
    std::function<void(std::string)> copy;
    std::function<void()> closed;
};

std::optional<ActionParam> requiredParameter(const ActionInfo& info);
void fillResult(const Model& model, std::string_view action, std::string_view text, ResultView& view);

class ResultWindow final : public Window {
public:
    ResultWindow(Canvas& canvas, const Model& model, const Theme& theme, ResultEvents events);
    ~ResultWindow() override;
    void open(ResultRequest request, POINT anchor);

private:
    LRESULT message(UINT message, WPARAM wParam, LPARAM lParam) override;
    void render();
    void layout();
    void createButton(int id, std::wstring_view name);
    void describe();
    void measure();
    void rescale(UINT dpi, const RECT& suggested);
    void moveFocus(bool backwards);
    void drawButton(const DRAWITEMSTRUCT& item) const;
    HWND createEdit(int id, DWORD style, std::wstring_view cue, EditHooks& hooks);
    bool key(int id, UINT message, WPARAM wParam);
    void calculate();
    void showBody();
    void chooseAction();
    void press(int button);
    void copy();
    RECT pixels(RectF rect) const;

    Canvas& canvas_;
    const Model& model_;
    Theme theme_;
    ResultEvents events_;
    ResultRequest request_;
    ResultView view_;
    Screen screen_;
    PointF size_;
    std::string output_;
    std::vector<const ActionInfo*> choices_;
    HWND body_ = nullptr, input_ = nullptr, parameter_ = nullptr, details_ = nullptr;
    EditHooks bodyHooks_, inputHooks_, parameterHooks_, detailsHooks_;
    std::array<HWND, 6> buttons_{};
    std::array<EditHooks, 6> buttonHooks_;
    std::vector<HWND> stops_;
    HFONT font_ = nullptr;
    Brush field_;
    WPARAM generation_ = 0;
    ULONGLONG openedAt_ = 0;
    bool opened_ = false;
};

class ToastWindow final : public Window {
public:
    ToastWindow(Canvas& canvas, const Theme& theme, std::function<void()> closed);
    void open(ToastView view, POINT cursor);
    bool progress() const { return view_.kind == ToastKind::Progress; }

private:
    LRESULT message(UINT message, WPARAM wParam, LPARAM lParam) override;
    void render(float opacity);
    Canvas& canvas_;
    Theme theme_;
    std::function<void()> closed_;
    ToastView view_;
    POINT origin_{};
    float scale_ = 1;
    bool animate_ = true;
    ULONGLONG openedAt_ = 0;
};

}
