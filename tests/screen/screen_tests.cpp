#include "screen/actions.h"
#include "screen/capture.h"
#include "screen/codes.h"
#include "screen/color.h"
#include "screen/painter.h"
#include "screen/record.h"
#include "screen/shapes.h"
#include "screen/stitch.h"
#include "shared/paths.h"
#include "test.h"

#include <algorithm>
#include <array>
#include <iostream>
#include <random>
#include <span>

using namespace mt;
using namespace mt::screen;

namespace {

struct Apartment {
    Apartment() { static_cast<void>(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED)); }
} apartment;

int readAll(const std::filesystem::path& folder) {
    int total = 0;
    for (const auto& entry : std::filesystem::directory_iterator(folder)) {
        if (entry.path().extension() != L".png") continue;
        ++total;
        const auto image = load(entry.path());
        MT_CHECK(image.has_value());
        const auto expected = readFile(std::filesystem::path(entry.path()).replace_extension(L".txt")).value_or("?");
        const auto codes = readCodes(*image);
        const bool good = codes.size() == 1 && (codes[0].kind == "qr") != entry.path().filename().native().starts_with(L"bar") && codes[0].text == expected;
        if (!good) std::cerr << "FAIL code " << entry.path().filename().string() << " found " << codes.size() << '\n';
        MT_CHECK(good);
    }
    return total;
}

Image bars(std::string_view modules, int unit, int height) {
    Image image((static_cast<int>(modules.size()) + 20) * unit, height, 0xFFFFFFFF);
    for (std::size_t i = 0; i < modules.size(); ++i) {
        if (modules[i] != '1') continue;
        for (int y = 4; y < height - 4; ++y) for (int x = 0; x < unit; ++x) image.at((static_cast<int>(i) + 10) * unit + x, y) = 0xFF000000;
    }
    return image;
}

Image turned(const Image& image) {
    Image result(image.height, image.width);
    for (int y = 0; y < image.height; ++y) for (int x = 0; x < image.width; ++x) result.at(image.height - 1 - y, x) = image.at(x, y);
    return result;
}

Image page(int width, int height, unsigned seed) {
    Image image(width, height, 0xFFFFFFFF);
    std::mt19937 random(seed);
    for (int y = 0; y < height; ++y) {
        if (y % 18 >= 12) continue;
        for (int x = 0; x < width; x += 1 + random() % 7) image.at(x, y) = 0xFF000000 | random() % 0x808080;
    }
    return image;
}

}

MT_TEST(qr_codes_from_another_encoder) {
    MT_CHECK(readAll(MT_FIXTURES) >= 12);
    wchar_t extra[MAX_PATH]{};
    if (GetEnvironmentVariableW(L"MT_EXTRA_CODES", extra, MAX_PATH)) std::cout << "extra " << readAll(extra) << '\n';
}

MT_TEST(noise_is_not_a_code) {
    std::mt19937 random(7);
    Image noise(320, 240);
    for (auto& pixel : noise.pixels) pixel = 0xFF000000 | random();
    MT_CHECK(readCodes(noise).empty());
    MT_CHECK(readCodes(page(400, 300, 3)).empty());
    MT_CHECK(readCodes(Image(40, 40, 0xFFFFFFFF)).empty());
    MT_CHECK(readCodes({}).empty());
}

MT_TEST(shop_barcodes) {
    const std::string ean13 = "10100010110100111011001100100110111101001110101010110011011011001000010101110010011101000100101";
    const std::string expected = "5901234123457";
    for (const int unit : {1, 2, 3}) {
        const auto codes = readCodes(bars(ean13, unit, 60));
        MT_CHECK(codes.size() == 1 && codes[0] == Code{"ean13", expected});
    }
    const auto side = readCodes(turned(bars(ean13, 2, 60)));
    MT_CHECK(side.size() == 1 && side[0].text == expected);
}

MT_TEST(colour_text_in_every_format) {
    MT_EQ(colorText(0x7C4DFF, "hex"), "#7C4DFF");
    MT_EQ(colorText(0x7C4DFF, "rgb"), "rgb(124, 77, 255)");
    MT_EQ(colorText(0x7C4DFF, "hsl"), "hsl(256, 100%, 65%)");
    MT_EQ(colorText(0x7C4DFF, "hsv"), "hsv(256, 70%, 100%)");
    MT_EQ(colorText(0x7C4DFF, "cmyk"), "cmyk(51%, 70%, 0%, 0%)");
    MT_EQ(colorText(0, "hsl"), "hsl(0, 0%, 0%)");
    MT_EQ(colorText(0, "cmyk"), "cmyk(0%, 0%, 0%, 100%)");
    MT_EQ(colorText(0xFFFFFF, "hsl"), "hsl(0, 0%, 100%)");
    MT_EQ(colorText(0xFF0001, "hsl"), "hsl(0, 100%, 50%)");
}

MT_TEST(long_page_is_joined_with_fixed_header_and_footer) {
    const auto document = page(300, 1400, 11);
    const auto header = page(300, 40, 21), footer = page(300, 30, 22);
    const int view = 400, body = view - 70;
    const auto frame = [&](int offset) {
        Image image(300, view);
        for (int x = 0; x < 300; ++x) {
            for (int y = 0; y < 40; ++y) image.at(x, y) = header.at(x, y);
            for (int y = 0; y < body; ++y) image.at(x, 40 + y) = document.at(x, offset + y);
            for (int y = 0; y < 30; ++y) image.at(x, view - 30 + y) = footer.at(x, y);
        }
        return image;
    };
    Stitcher stitcher;
    for (const int offset : {0, 120, 240, 361, 480, 700, 901, 1070}) MT_CHECK(stitcher.add(frame(offset)) == Stitcher::Step::Added);
    MT_CHECK(stitcher.add(frame(1070)) == Stitcher::Step::Same);
    const auto result = stitcher.result();
    MT_EQ(result.height, 40 + 1400 + 30);
    MT_CHECK(std::ranges::equal(std::span(result.pixels).subspan(40 * 300, 1400 * 300), document.pixels));
    MT_CHECK(stitcher.add(page(300, view, 99)) == Stitcher::Step::Lost);
}

MT_TEST(stitching_sees_through_repeating_cards) {
    constexpr int period = 330, view = 900;
    Image document(300, 3000, 0xFFFFFFFF);
    const auto noise = page(300, 3000, 77);
    for (int card = 0; card * period + period <= document.height; ++card) for (int y = 0; y < period; ++y) {
        const int row = card * period + y;
        for (int x = 20; x < 280; ++x) {
            if (y == 10 || y == 300) document.at(x, row) = 0xFF808080;
            if (y >= 260 && y < 280 && x < 120) document.at(x, row) = noise.at(x, y);
            if (y >= 40 && y < 48) document.at(x, row) = noise.at(x, row);
        }
    }
    const auto frame = [&](int offset) { return crop(document, {0, offset, 300, offset + view}); };
    for (int offset = 0; offset < 1000; offset += 170) for (int shift = 30; shift <= 500; shift += 10) {
        const auto found = findShift(frame(offset), frame(offset + shift));
        MT_CHECK(!found || found->shift == shift);
        if (shift < 300) MT_CHECK(found.has_value());
    }
}

MT_TEST(pixelation_removes_the_source) {
    auto image = page(64, 64, 5);
    const auto before = image;
    pixelate(image, {8, 8, 40, 40}, 8);
    for (int y = 8; y < 40; ++y) for (int x = 8; x < 40; ++x) MT_EQ(image.at(x, y), image.at(x / 8 * 8, y / 8 * 8));
    MT_EQ(image.at(50, 50), before.at(50, 50));
    pixelate(image, {-50, -50, 500, 500}, 200);
    MT_CHECK(blank(image));
}

MT_TEST(pictures_survive_files_and_cropping) {
    const auto image = page(37, 21, 9);
    const auto bytes = encode(image, "png");
    const auto again = decode(bytes);
    MT_CHECK(again && again->pixels == image.pixels);
    const auto part = crop(image, {30, 15, 100, 100});
    MT_CHECK(part.width == 7 && part.height == 6 && part.at(0, 0) == image.at(30, 15));
    MT_CHECK(crop(image, {50, 50, 60, 60}).empty());
    const auto folder = dataDir() / L"снимки";
    std::filesystem::create_directories(folder);
    const auto first = freeName(folder, L"Снимок", L".png");
    MT_CHECK(save(image, first));
    const auto second = freeName(folder, L"Снимок", L".png");
    MT_CHECK(second != first && second.filename() == L"Снимок (2).png");
    MT_CHECK(load(first)->pixels == image.pixels);
    std::filesystem::remove_all(folder);
}

MT_TEST(drawing_history_and_hits) {
    Drawing drawing;
    drawing.add({Tool::Arrow, {{10, 10}, {100, 10}}});
    drawing.add({Tool::Number, {{200, 200}}, 0xFF0000, 4, {}, drawing.nextNumber()});
    MT_EQ(drawing.nextNumber(), 2);
    MT_CHECK(drawing.hit({50, 12}, 3) == std::size_t(0));
    MT_CHECK(!drawing.hit({50, 40}, 3));
    drawing.remove(0);
    MT_CHECK(drawing.undo() && drawing.shapes().size() == 2);
    MT_CHECK(drawing.redo() && drawing.shapes().size() == 1);
    MT_CHECK(drawing.undo());
    drawing.add({Tool::Line, {{0, 0}, {5, 5}}});
    MT_CHECK(!drawing.canRedo());
    MT_CHECK(!meaningful({Tool::Text, {{0, 0}}, 0, 4, L"  "}));
    MT_CHECK(!meaningful({Tool::Line, {{0, 0}, {1, 1}}}));
    const auto end = straighten({0, 0}, {100, 8}, false);
    MT_CHECK(std::abs(end.y) < 0.01f);
}

MT_TEST(annotations_are_rendered_into_the_picture) {
    const Image image(200, 120, 0xFFFFFFFF);
    const std::vector<Shape> shapes{{Tool::Box, {{-90, 20}, {-40, 60}}, 0xFF0000, 4}, {Tool::Text, {{-95, 70}}, 0x0000FF, 4, L"Текст"}};
    const auto result = render(image, {0, 0, 200, 120}, shapes, {100, 0});
    MT_CHECK(result.width == 200 && result.height == 120);
    MT_EQ(result.at(10, 40), 0xFFFF0000u);
    MT_EQ(result.at(35, 40), 0xFFFFFFFFu);
    MT_CHECK(std::ranges::any_of(result.pixels, [](std::uint32_t color) { return (color & 0xFF) > 200 && ((color >> 16) & 255) < 60; }));
}

MT_TEST(recording_command_line) {
    const auto area = evenArea({-1920, 5, -1919 + 641, 5 + 361});
    MT_CHECK((area.right - area.left) % 2 == 0 && (area.bottom - area.top) % 2 == 0);
    const auto line = commandLine(L"C:\\Program Files\\ffmpeg.exe", recordArguments({area, 30, true}, L"C:\\Мои видео\\Запись.mp4"));
    MT_CHECK(line.starts_with(L"\"C:\\Program Files\\ffmpeg.exe\" "));
    MT_CHECK(line.find(L"-offset_x -1920 -offset_y 5") != std::wstring::npos);
    MT_CHECK(line.ends_with(L"\"C:\\Мои видео\\Запись.mp4\""));
}

MT_TEST(tight_barcodes_and_tiff_files) {
    const auto wide = bars("10101000110100111010011110100011011000101011100101110010110011011001010000101001110100101", 3, 60);
    if (const auto found = readCodes(wide); !found.empty()) {
        const auto tight = readCodes(crop(wide, {30, 0, wide.width - 30, 60}));
        MT_CHECK(tight.size() == 1 && tight[0].text == found[0].text);
    }
    const auto file = dataDir() / L"снимок.tif";
    const auto image = page(20, 20, 3);
    MT_CHECK(save(image, file));
    const auto head = readFile(file).value_or("");
    MT_CHECK(head.starts_with("II") || head.starts_with("MM"));
    MT_CHECK(load(file)->pixels == image.pixels);
    std::filesystem::remove(file);
}

MT_TEST(window_under_the_pointer_prefers_the_top_one) {
    const std::vector<Target> targets{{nullptr, {10, 10, 50, 50}}, {nullptr, {0, 0, 100, 100}}};
    MT_CHECK(targetAt(targets, {20, 20}) == &targets[0]);
    MT_CHECK(targetAt(targets, {80, 80}) == &targets[1]);
    MT_CHECK(!targetAt(targets, {200, 20}));
}

MT_TEST(every_screen_action_belongs_to_a_program) {
    ActionRegistry registry;
    registerScreenActions(registry);
    MT_EQ(registry.all().size(), 15u);
    for (const auto* info : registry.all()) MT_CHECK(info->host == "screen" || info->host == "clip");
}
