#pragma once

#include "palette/window.h"
#include "screen/painter.h"

namespace mt::screenapp {

class Surface : public palette::Window {
public:
    void paintNow();

protected:
    void open(DWORD exStyle, RECT area, bool secret);
    virtual void draw(screen::Painter& painter) = 0;
    virtual void lost() {}
    LRESULT message(UINT message, WPARAM wParam, LPARAM lParam) override;
    void refresh() { InvalidateRect(handle(), nullptr, FALSE); }
    screen::Painter painter_;

private:
    void render();
    Microsoft::WRL::ComPtr<ID2D1HwndRenderTarget> target_;
};

std::wstring wide(std::string_view text);
std::wstring label(std::string_view key);
std::wstring label(std::string_view key, std::wstring_view value);
void notify(std::string_view key, std::wstring_view value = {}, bool error = false);
bool pump();
void pumpFor(DWORD milliseconds);
void inBackground(const std::function<void()>& work);

}
