#pragma once

#include "canvas.h"
#include "state.h"
#include "shared/settings.h"

namespace mt {

struct DisplayItem {
    std::wstring title, secondary, hotkey, disabled;
    std::string icon;
    std::vector<unsigned> emphasis;
    bool submenu = false, network = false, format = false, danger = false;
};

struct QuickDisplay {
    std::wstring expression, value, hint;
    std::string copy;
    bool error = false;
};

struct PanelView {
    std::vector<DisplayItem> rows;
    PanelState state;
    std::wstring context, query, placeholder, footer, empty, release;
    std::optional<QuickDisplay> answer;
    std::optional<DisplayItem> dock;
    bool breadcrumb = false, liveEdit = false, showScroll = false, hold = false;
    int count() const;
};

struct RadialView {
    std::wstring breadcrumb, cancel, back, loading;
    std::optional<DisplayItem> dock;
    bool captionAbove = false, paused = false;
    float fanOpacity = 1, fanOffset = 0;
    bool closingFan = false;
    const RadialLayout* previousFan = nullptr;
};

struct ResultView {
    DisplayItem action;
    std::wstring body, notice, close, copy, input, picker, parameter, details, detailsLabel, logLabel;
    std::vector<std::pair<std::wstring, std::wstring>> counts;
    bool manual = false, hasParameter = false, error = false, detailOpen = false, hasLog = false, liveEdit = false;
    int hovered = 0, focused = 0;
    float noticeHeight = 0;
};

struct AskView {
    DisplayItem action;
    std::wstring files, label, hint, run, cancel, value;
    bool live = false;
    int hovered = 0, focused = 0;
};

enum class ToastKind { Success, Warning, Error, Progress };

struct ToastView {
    std::wstring title, preview;
    ToastKind kind = ToastKind::Success;
    float turn = 0;
};

struct RadialLabel {
    MenuPath path;
    RectF box;
    bool shown = false, complete = false;
};

struct ContrastColors {
    uint32_t window, text, disabled, highlight, highlightText;
};

using ItemView = std::function<DisplayItem(const MenuNode&)>;

PointF radialSize(const RadialMetrics&);
RectF radialDock(const RadialMetrics&);
RectF panelDock(MenuStyle, PointF size);
PointF panelSize(MenuStyle, const PanelView&, const Theme&);
PointF panelLimit(MenuStyle, const Theme&);
RectF panelRow(MenuStyle, const PanelView&, const Theme&, int index);
int panelHit(MenuStyle, const PanelView&, const Theme&, PointF);
PointF resultSize(Canvas&, ResultView&);
RectF resultBody(const ResultView&, PointF);
RectF resultPicker(const ResultView&, PointF);
RectF resultParameter(PointF);
RectF resultButton(const ResultView&, PointF, int id);
RectF resultDetails(const ResultView&, PointF);
PointF askSize();
RectF askField();
RectF askButton(int id);
PointF toastSize(Canvas&, const ToastView&);
std::vector<RadialLabel> radialLabels(Canvas&, const RadialState&, const ItemView&);
double contrastRatio(uint32_t first, uint32_t second);
uint32_t accentMark(const Theme&, uint32_t fill);
Theme activeTheme(Theme theme, bool active);

void drawRadial(Canvas&, const Theme&, const RadialState&, const RadialView&, const ItemView&);
void drawPanel(Canvas&, const Theme&, MenuStyle, const PanelView&);
void drawResult(Canvas&, const Theme&, const ResultView&, PointF size);
void drawAsk(Canvas&, const Theme&, const AskView&);
void drawToast(Canvas&, const Theme&, PointF size, const ToastView&);
Theme contrastTheme(Theme theme, const ContrastColors& colors);
Theme systemContrast(Theme theme);

}

