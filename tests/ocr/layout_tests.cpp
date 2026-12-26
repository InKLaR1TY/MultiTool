#include "ocr/detail.h"
#include "test.h"

#include <array>
#include <limits>

using namespace mt::ocr;

MT_TEST(ocr_layout_reads_columns_top_to_bottom) {
    const Word words[] = {
        {"second", {185, 40, 46, 12}}, {"Left", {10, 20, 23, 12}},
        {"line", {245, 21, 18, 11}}, {"column", {10, 40, 42, 12}},
        {"Right", {185, 20, 35, 12}}, {"first", {38, 21, 24, 11}},
        {"line", {235, 41, 18, 10}}, {"second", {56, 40, 46, 12}},
        {"line", {106, 41, 18, 11}}, {"first", {222, 20, 21, 12}}
    };
    const auto result = layout(words);
    MT_EQ(result.errorKey, "");
    MT_EQ(result.text, "Left first column second line\n\nRight first line second line");
    MT_EQ(result.columns.size(), 2u);
    MT_EQ(result.paragraphs.size(), 2u);
    MT_EQ(result.lines.size(), 4u);
    MT_EQ(result.lines[1].firstWord, 2u);
    MT_EQ(result.lines[1].wordCount, 3u);
    MT_EQ(result.lines[1].box.width, 114.0);
    MT_EQ(result.columns[1].firstParagraph, 1u);
}

MT_TEST(ocr_layout_keeps_heading_and_paragraph_breaks) {
    const Word words[] = {
        {"Heading", {10, 0, 190, 15}},
        {"Left", {10, 35, 29, 10}}, {"one", {43, 35, 25, 10}},
        {"two", {10, 49, 25, 10}},
        {"Right", {145, 35, 30, 10}}, {"one", {179, 35, 26, 10}},
        {"two", {145, 49, 26, 10}}, {"Three", {156, 66, 28, 10}}
    };
    const auto result = layout(words);
    MT_EQ(result.errorKey, "");
    MT_EQ(result.text, "Heading\n\nLeft one two\n\nRight one two\n\nThree");
    MT_EQ(result.columns.size(), 3u);
    MT_EQ(result.columns.back().paragraphCount, 2u);
    MT_EQ(result.paragraphs.back().firstLine, 5u);
}

MT_TEST(ocr_layout_joins_hyphens_only_between_compatible_lines) {
    const Word words[] = {
        {"re-", {5, 1, 16, 10}}, {"cognize", {5, 14, 30, 10}}, {"well-known", {39, 14, 52, 10}},
        {"сло‐", {5, 28, 22, 10}}, {"во", {5, 42, 13, 10}}, {"end-", {23, 42, 24, 10}},
        {"Upper", {5, 56, 33, 10}}, {"12-", {43, 56, 18, 10}}, {"34", {5, 70, 12, 10}},
        {"last-", {20, 70, 21, 10}}, {"paragraph", {5, 102, 48, 10}}
    };
    const auto result = layout(words);
    MT_EQ(result.errorKey, "");
    MT_EQ(result.text, "recognize well-known слово end- Upper 12- 34 last-\n\nparagraph");
    MT_EQ(result.columns.size(), 1u);
    MT_EQ(result.columns[0].paragraphCount, 2u);
    MT_EQ(result.words[0].text, "re-");
    MT_EQ(result.words[3].text, "сло‐");
}

MT_TEST(ocr_layout_rejects_invalid_text_and_boxes) {
    const Box box{1, 1, 10, 10};
    const Word invalid[] = {
        {"\xc0\x80", box}, {"\xed\xa0\x80", box}, {"\xf4\x90\x80\x80", box}, {"\xe2\x82", box},
        {"bad\nword", box}, {"", box}, {"word", {0, 0, -1, 4}},
        {"word", {0, 0, 4, std::numeric_limits<double>::quiet_NaN()}},
        {"word", {32768, 0, 1, 4}}
    };
    for (const auto& word : invalid) {
        const auto result = layout({&word, 1});
        MT_EQ(result.errorKey, "error.ocr.invalid_word");
        MT_CHECK(result.words.empty());
    }
    const Word utf8{"Ёж🙂", box};
    MT_EQ(layout({&utf8, 1}).text, utf8.text);
    MT_EQ(layout({}).errorKey, "");
}

MT_TEST(ocr_limits_and_control_before_engine_work) {
    const std::stop_source stopped = [] {
        std::stop_source source;
        source.request_stop();
        return source;
    }();
    Options options;
    options.control.stop = stopped.get_token();
    MT_EQ(recognize({}, options).errorKey, "error.ocr.cancelled");
    MT_EQ(installedLanguages(options.control).errorKey, "error.ocr.cancelled");
    MT_EQ(layout({}, options.control).errorKey, "error.ocr.cancelled");
    options.control = {{}, std::chrono::steady_clock::time_point{}};
    MT_EQ(layout({}, options.control).errorKey, "error.ocr.deadline");
    MT_EQ(recognize({}, options).errorKey, "error.ocr.deadline");
    MT_EQ(installedLanguages(options.control).errorKey, "error.ocr.deadline");
    MT_EQ(recognize({}).errorKey, "error.ocr.empty_image");
    options = {};
    options.scale = 4;
    MT_EQ(recognize({}, options).errorKey, "error.ocr.invalid_options");
    const std::array unsupported{std::byte{'<'}, std::byte{'?'}};
    MT_EQ(recognize(unsupported).errorKey, "error.ocr.unsupported_image");
    const std::array corrupt{std::byte{'B'}, std::byte{'M'}};
    MT_EQ(recognize(corrupt).errorKey, "error.ocr.decode_failed");

    const Word longWord{std::string(detail::maxWordBytes + 1, 'a'), {1, 1, 1, 1}};
    MT_EQ(layout({&longWord, 1}).errorKey, "error.ocr.result_limit");
    const std::vector<Word> overLimit(detail::maxWords + 1);
    MT_EQ(layout(overLimit).errorKey, "error.ocr.result_limit");
}

MT_TEST(ocr_tile_plan_overlaps_and_covers_both_axes) {
    const auto tiles = detail::planTiles(3850, 2250, 2048);
    MT_EQ(tiles.size(), 4u);
    MT_EQ(tiles[0].x, 0);
    MT_EQ(tiles[0].y, 0);
    MT_EQ(tiles[3].x + tiles[3].width, 3850);
    MT_EQ(tiles[3].y + tiles[3].height, 2250);
    MT_EQ(detail::right(tiles[0].core), tiles[1].core.x);
    MT_EQ(detail::bottom(tiles[0].core), tiles[2].core.y);
    MT_CHECK(tiles[0].x + tiles[0].width - tiles[1].x >= 192);
    for (const auto& tile : tiles) {
        MT_CHECK(tile.width <= 2048 && tile.height <= 2048);
        MT_CHECK(tile.core.x >= tile.x && tile.core.y >= tile.y);
        MT_CHECK(detail::right(tile.core) <= tile.x + tile.width);
        MT_CHECK(detail::bottom(tile.core) <= tile.y + tile.height);
    }
    const auto narrow = detail::planTiles(2049, 80, 2048);
    MT_EQ(narrow.size(), 2u);
    MT_EQ(narrow.back().x, 1);
}

MT_TEST(ocr_maps_deskewed_boxes_to_source_pixels) {
    const detail::Tile tile{100, 20, 100, 80, {}};
    const auto box = detail::projectBox({60, 40, 20, 10}, tile, 2, 1, 0);
    MT_EQ(box.x, 70.0);
    MT_EQ(box.y, 35.0);
    MT_EQ(box.width, 5.0);
    MT_EQ(box.height, 10.0);
}

MT_TEST(ocr_sampling_scales_edges_and_overlap_consistently) {
    const detail::Image image{2, 2, {0, 100, 200, 255}};
    std::array<std::uint8_t, 16> full{};
    detail::sample(image, {0, 0, 4, 4, {}}, 2, full, 4, {});
    MT_EQ(full[0], 0);
    MT_EQ(full[1], 50);
    MT_EQ(full[5], 138);
    MT_EQ(full[15], 255);
    std::array<std::uint8_t, 6> tile{};
    detail::sample(image, {1, 1, 2, 2, {}}, 2, tile, 3, {});
    MT_EQ(tile[0], full[5]);
    MT_EQ(tile[2], 0);
    MT_EQ(tile[4], full[10]);
}

MT_TEST(ocr_merges_competing_languages_and_overlap_without_losing_other_words) {
    std::vector<detail::Detection> detections{
        {{"np", {203, 10, 20, 14}}, 0, Language::English, true, true},
        {{"NPHBET", {188, 10, 63, 14}}, 1, Language::English, false, true},
        {{"Привет", {189, 10, 62, 13}}, 2, Language::Russian, false, true},
        {{"Привет", {190, 11, 62, 13}}, 3, Language::Russian, false, false},
        {{"hello", {259, 10, 40, 14}}, 1, Language::English, false, true},
        {{"he", {260, 10, 14, 13}}, 2, Language::Russian, false, true},
        {{"llo", {274, 10, 24, 13}}, 2, Language::Russian, false, true},
        {{"42", {302, 10, 20, 13}}, 2, Language::Russian, false, true}
    };
    const auto words = detail::mergeDetections(std::move(detections), 400, 50, 2, {});
    const auto result = layout(words);
    MT_EQ(result.text, "Привет hello 42");
    MT_EQ(result.words[0].box.x, 189.0);
}
