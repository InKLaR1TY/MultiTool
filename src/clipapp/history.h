#pragma once

#include "paste.h"
#include "screenapp/surface.h"

#include <map>
#include <set>

namespace mt::clipapp {

class History : public screenapp::Surface {
public:
    History(Settings settings, clip::Store& store, HWND target);
    ~History() override;
    void run();

protected:
    void draw(screen::Painter& painter) override;
    void lost() override { pictures_.clear(); }
    LRESULT message(UINT message, WPARAM wParam, LPARAM lParam) override;

private:
    struct Row { D2D1_RECT_F area; std::size_t index; };
    float unit(float value) const { return value * scale_; }
    void place();
    void filter();
    void select(int index);
    void drawConsent(screen::Painter& painter);
    void drawRow(screen::Painter& painter, const Row& row);
    float rowHeight(const clip::Item& item);
    std::vector<Row> rows();
    D2D1_RECT_F listArea() const;
    D2D1_RECT_F tab(int index) const;
    D2D1_RECT_F consentButton(int index) const;
    const clip::Item* current() const;
    std::vector<std::string> chosen() const;
    bool key(UINT message, WPARAM wParam);
    void click(POINT point, bool control);
    void menu(POINT point);
    void mark(const std::string& id);
    void finish(bool plain, std::string_view transform = {});
    void copyOnly();
    void queue();
    void erase();
    void enable();
    void reload();
    ID2D1Bitmap* picture(screen::Painter& painter, const clip::Item& item);
    std::wstring meta(const clip::Item& item) const;

    Settings settings_;
    Theme theme_;
    clip::Store& store_;
    Paster paster_;
    HWND edit_ = nullptr;
    HFONT font_ = nullptr;
    palette::Brush field_;
    palette::EditHooks hooks_;
    std::vector<const clip::Item*> shown_;
    std::vector<std::string> marked_;
    std::map<std::string, Microsoft::WRL::ComPtr<ID2D1Bitmap>, std::less<>> pictures_;
    std::map<std::string, float, std::less<>> heights_;
    std::vector<float> tabs_;
    float scale_ = 1, width_ = 0, height_ = 0, offset_ = 0;
    int selected_ = 0, tab_ = 0, hovered_ = -1;
    bool consent_ = false, busy_ = false, done_ = false;
};

}
