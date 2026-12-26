#include "screen/view.h"
#include "shared/i18n.h"
#include "test.h"

#include <wincodec.h>

using namespace mt;
using namespace mt::screen;

namespace {

Image wallpaper(int width, int height) {
    Image image(width, height, 0xFFF4F4F6);
    for (int y = 80; y < 520; ++y) for (int x = 120; x < 760; ++x) image.at(x, y) = y < 112 ? 0xFF3A6EA5 : 0xFFFFFFFF;
    for (int line = 0; line < 12; ++line) for (int y = 0; y < 8; ++y) for (int x = 0; x < 300 + line * 23 % 200; ++x)
        if (x % 11 < 8) image.at(150 + x, 140 + line * 28 + y) = 0xFF333344;
    return image;
}

View make(Mode mode, POINT pointer = {300, 300}) {
    return View(wallpaper(1200, 700), {{nullptr, {120, 80, 760, 520}}}, {{{0, 0, 1200, 700}, 1}}, {mode, Settings::load().theme(), "hex", pointer});
}

void drag(View& view, POINT from, POINT to, bool shift = false) {
    view.motion(from, false);
    view.down(from, shift);
    view.motion({(from.x + to.x) / 2, (from.y + to.y) / 2}, shift);
    view.up(to, shift);
}

void press(View& view, std::string_view id) {
    for (const auto& button : view.buttons()) if (button.id == id) {
        const POINT point{static_cast<LONG>((button.area.left + button.area.right) / 2), static_cast<LONG>((button.area.top + button.area.bottom) / 2)};
        view.motion(point, false);
        view.down(point, false);
        view.up(point, false);
        return;
    }
    throw std::runtime_error("no button " + std::string(id));
}

void show(View& view, const wchar_t* name) {
    Microsoft::WRL::ComPtr<IWICImagingFactory> wic;
    Microsoft::WRL::ComPtr<IWICBitmap> bitmap;
    Microsoft::WRL::ComPtr<ID2D1RenderTarget> target;
    MT_CHECK(SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic))));
    MT_CHECK(SUCCEEDED(wic->CreateBitmap(1200, 700, GUID_WICPixelFormat32bppPBGRA, WICBitmapCacheOnLoad, &bitmap)));
    Painter painter;
    MT_CHECK(SUCCEEDED(painter.factory()->CreateWicBitmapRenderTarget(bitmap.Get(), D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_DEFAULT,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96, 96), &target)));
    painter.attach(target.Get());
    target->BeginDraw();
    view.draw(painter);
    MT_CHECK(SUCCEEDED(target->EndDraw()));
    view.release();
    wchar_t folder[MAX_PATH]{};
    if (!GetEnvironmentVariableW(L"MT_RENDER_DIR", folder, MAX_PATH)) return;
    Image image(1200, 700);
    bitmap->CopyPixels(nullptr, 4800, static_cast<UINT>(image.pixels.size() * 4), reinterpret_cast<BYTE*>(image.pixels.data()));
    for (auto& color : image.pixels) color |= 0xFF000000;
    MT_CHECK(save(image, std::filesystem::path(folder) / (std::wstring(name) + L".png")));
}

}

MT_TEST(region_is_edited_and_copied) {
    setLanguage("ru");
    auto view = make(Mode::Region);
    show(view, L"region");
    drag(view, {200, 120}, {700, 400});
    MT_CHECK(view.editing());
    const auto area = view.selection();
    MT_CHECK(area.left == 200 && area.top == 120 && area.right == 701 && area.bottom == 401);
    press(view, "screen.tool.arrow");
    drag(view, {250, 350}, {420, 220});
    press(view, "screen.tool.box");
    press(view, "color.3");
    drag(view, {430, 150}, {600, 230});
    press(view, "screen.tool.number");
    drag(view, {260, 160}, {260, 160});
    drag(view, {300, 160}, {300, 160});
    press(view, "screen.tool.text");
    drag(view, {450, 300}, {450, 300});
    MT_CHECK(view.typing());
    for (const wchar_t ch : std::wstring(L"Проверка")) view.character(ch);
    view.key(VK_RETURN, false, false);
    MT_CHECK(!view.typing());
    press(view, "screen.tool.blur");
    drag(view, {480, 330}, {680, 390});
    press(view, "screen.tool.marker");
    drag(view, {220, 260}, {400, 262});
    MT_EQ(view.drawing().shapes().size(), 7u);
    MT_EQ(view.drawing().shapes()[3].number, 2);
    show(view, L"editor");
    view.key('Z', false, true);
    MT_EQ(view.drawing().shapes().size(), 6u);
    MT_CHECK(view.outcome() == Outcome::None);
    const auto picture = view.picture();
    MT_CHECK(picture.width == 501 && picture.height == 281);
    view.key(VK_ESCAPE, false, false);
    MT_CHECK(view.tool() == Tool::Select && view.outcome() == Outcome::None);
    view.key(VK_RETURN, false, false);
    MT_CHECK(view.outcome() == Outcome::Copy);
}

MT_TEST(click_takes_the_window_and_double_click_copies) {
    auto view = make(Mode::Region);
    drag(view, {300, 300}, {300, 300});
    MT_CHECK(view.editing() && view.selection().left == 120 && view.selection().bottom == 520);
    MT_CHECK(view.doubleClick({300, 300}) && view.outcome() == Outcome::Copy);
}

MT_TEST(selection_moves_resizes_and_stays_on_screen) {
    auto view = make(Mode::Region);
    drag(view, {300, 200}, {600, 400});
    drag(view, {400, 300}, {-900, -900});
    MT_CHECK(view.selection().left == 0 && view.selection().top == 0 && view.selection().right == 301);
    drag(view, {301, 201}, {2000, 2000});
    MT_CHECK(view.selection().right == 1200 && view.selection().bottom == 700);
    view.key(VK_LEFT, true, false);
    MT_EQ(view.selection().right, 1199);
}

MT_TEST(toolbar_stays_on_screen_for_the_whole_screen) {
    auto view = make(Mode::Full);
    MT_CHECK(view.editing());
    press(view, "screen.tool.pen");
    for (const auto& button : view.buttons())
        MT_CHECK(button.area.left >= 0 && button.area.top >= 0 && button.area.right <= 1200 && button.area.bottom <= 700);
    show(view, L"full");
}

MT_TEST(colours_are_picked_and_collected) {
    auto view = make(Mode::Color, {130, 100});
    show(view, L"color");
    view.wheel(-1);
    MT_EQ(view.colorFormat(), "rgb");
    view.down({130, 100}, true);
    MT_CHECK(view.outcome() == Outcome::None);
    show(view, L"palette");
    view.down({130, 200}, false);
    MT_CHECK(view.outcome() == Outcome::Color);
    MT_EQ(view.text(), "rgb(58, 110, 165)\r\nrgb(255, 255, 255)");
}

MT_TEST(ruler_measures_free_space_and_lines) {
    auto view = make(Mode::Ruler, {130, 130});
    show(view, L"ruler");
    drag(view, {200, 200}, {299, 200});
    show(view, L"ruler-line");
    view.key('C', false, true);
    MT_EQ(view.text(), "100 × 1");
    auto other = make(Mode::Ruler, {130, 90});
    drag(other, {130, 90}, {130, 90});
    MT_EQ(other.text(), "640 × 32");
}

MT_TEST(every_mode_ends_with_its_result_and_escape_cancels) {
    for (const auto& [mode, outcome] : {std::pair{Mode::Text, Outcome::Text}, {Mode::Code, Outcome::Code}, {Mode::Scroll, Outcome::Scroll},
        {Mode::Record, Outcome::Record}, {Mode::Pin, Outcome::Pin}}) {
        auto view = make(mode);
        drag(view, {200, 200}, {400, 300});
        MT_CHECK(view.outcome() == outcome);
        auto cancelled = make(mode);
        cancelled.key(VK_ESCAPE, false, false);
        MT_CHECK(cancelled.outcome() == Outcome::Cancel);
    }
    auto lens = make(Mode::Lens);
    lens.wheel(3);
    show(lens, L"lens");
    lens.down({10, 10}, false);
    MT_CHECK(lens.outcome() == Outcome::Cancel);
}
