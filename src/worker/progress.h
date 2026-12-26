#pragma once

#include "job.h"
#include "shared/settings.h"

#include <array>
#include <d2d1.h>
#include <dwrite.h>
#include <wrl/client.h>

namespace mt::worker {

struct ProgressStyle {
    Theme theme;
    bool light;
};

ProgressStyle progressStyle(const Settings& settings);
std::wstring timeLeft(double seconds);

class ProgressWindow {
public:
    ProgressWindow(Batch& batch, Theme theme, bool light, std::string target);
    ~ProgressWindow();
    bool create(HINSTANCE instance, Snapshot snapshot);
    void update(Snapshot snapshot);
    bool hovered() const;
    bool visible() const;
    bool animating() const;
    bool shownSinceCompletion() const { return seen_; }
    void show();
    HWND handle() const { return window_; }

private:
    static constexpr std::size_t rowLimit = 3;
    static LRESULT CALLBACK procedure(HWND, UINT, WPARAM, LPARAM);
    LRESULT dispatch(UINT, WPARAM, LPARAM);
    void place();
    LONG freeBottom(const RECT& base) const;
    void createTooltip(HINSTANCE instance);
    void layoutTooltip();
    void openLog(const Row& row);
    void hide();
    void scroll(int rows);
    void followRunning();
    void layoutButtons();
    void command(unsigned id);
    void drawButton(const DRAWITEMSTRUCT& item) const;
    void paint();
    void text(std::wstring_view value, D2D1_RECT_F box, float size, uint32_t color,
        bool strong = false, bool mono = false, bool right = false, bool middle = false);
    int px(float dip) const;
    float rowHeight() const;
    float rowTop(std::size_t row) const;
    float rightEdge() const;

    Batch& batch_;
    Theme theme_;
    bool light_;
    std::wstring target_;
    Snapshot snapshot_;
    HWND window_ = nullptr;
    HWND close_ = nullptr;
    std::array<std::array<HWND, 2>, rowLimit> buttons_{};
    HWND tooltip_ = nullptr;
    std::array<std::wstring, rowLimit> tooltips_;
    bool seen_ = false;
    UINT control_ = 0;
    UINT dpi_ = 96;
    std::size_t offset_ = 0;
    bool follow_ = true;
    ULONGLONG shown_ = 0;
    ULONGLONG animated_ = GetTickCount64();
    Microsoft::WRL::ComPtr<ID2D1Factory> d2d_;
    Microsoft::WRL::ComPtr<IDWriteFactory> write_;
    Microsoft::WRL::ComPtr<ID2D1HwndRenderTarget> surface_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brush_;
};

}

