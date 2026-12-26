#pragma once

#include "capture.h"
#include "painter.h"
#include "shared/settings.h"

#include <functional>

namespace mt::screen {

enum class Mode { Region, Window, Full, Text, Code, Color, Ruler, Lens, Scroll, Record, Pin };
enum class Outcome { None, Cancel, Copy, Save, SaveAs, Text, Code, Color, Measure, Scroll, Record, Pin };
enum class Pointer { Arrow, Cross, Move, Hand, Text, Horizontal, Vertical, Falling, Rising };

std::optional<Mode> modeOf(std::string_view action);

struct Monitor {
    RECT area{};
    float scale = 1;
};

struct ViewOptions {
    Mode mode = Mode::Region;
    Theme theme{};
    std::string colorFormat = "hex";
    POINT pointer{};
};

struct Button {
    std::string id;
    D2D1_RECT_F area{};
};

class View {
public:
    View(Image shot, std::vector<Target> targets, std::vector<Monitor> monitors, ViewOptions options);

    void draw(Painter& painter);
    void down(POINT point, bool shift);
    void motion(POINT point, bool shift);
    void up(POINT point, bool shift);
    bool doubleClick(POINT point);
    void wheel(int steps);
    void key(int code, bool shift, bool control);
    void character(wchar_t value);
    void paste(std::wstring_view text);
    void targetLost();
    void cancel() { finish(Outcome::Cancel); }
    void release();

    Outcome outcome() const { return outcome_; }
    void resume() { outcome_ = Outcome::None; }
    Pointer pointer() const;
    bool editing() const { return editing_; }
    bool typing() const { return typing_; }
    RECT selection() const { return selection_; }
    Image picture() const;
    std::string text() const { return text_; }
    const std::string& colorFormat() const { return options_.colorFormat; }
    std::vector<Button> buttons() const;
    const Drawing& drawing() const { return drawing_; }
    Tool tool() const { return tool_; }

private:
    enum class Drag { None, Select, Move, Resize, Draw, Shape, Measure };
    const Monitor& monitor(POINT point) const;
    float scale() const;
    std::uint32_t colorAt(POINT point) const;
    void beginEdit(RECT area);
    void press(std::string_view id);
    void finish(Outcome outcome) { outcome_ = outcome; }
    void choose(RECT area);
    void endText();
    void measureAround();
    int handleAt(POINT point) const;
    std::vector<D2D1_POINT_2F> handles() const;
    std::string buttonAt(POINT point) const;
    void drawShade(Painter& painter, RECT area) const;
    void drawLabel(Painter& painter, std::wstring_view value, D2D1_POINT_2F place, bool centered = false, const POINT* home = nullptr) const;
    void drawLoupe(Painter& painter);
    void drawBars(Painter& painter) const;
    void drawRuler(Painter& painter);
    void drawShapes(Painter& painter);
    void drawHint(Painter& painter) const;

    Image shot_;
    std::vector<Target> targets_;
    std::vector<Monitor> monitors_;
    ViewOptions options_;
    Drawing drawing_;
    Microsoft::WRL::ComPtr<ID2D1Bitmap> bitmap_;
    std::vector<std::pair<Shape, Microsoft::WRL::ComPtr<ID2D1Bitmap>>> blurred_;
    POINT pointer_{}, start_{}, grabbed_{};
    RECT selection_{}, saved_{}, around_{};
    std::optional<std::size_t> chosen_;
    std::vector<std::pair<POINT, POINT>> lines_;
    std::vector<std::uint32_t> palette_;
    Shape current_;
    std::string text_, hovered_;
    Tool tool_ = Tool::Select;
    std::uint32_t color_ = 0xE5484D;
    float width_ = 4;
    float zoom_ = 2;
    int handle_ = -1;
    Drag drag_ = Drag::None;
    Outcome outcome_ = Outcome::None;
    bool editing_ = false, typing_ = false, measured_ = false, straight_ = false;
};

}
