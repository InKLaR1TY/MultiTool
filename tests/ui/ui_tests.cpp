#include "ui/render.h"
#include "ui/search.h"
#include "ui/state.h"
#include "test.h"

#include <algorithm>
#include <cmath>

using namespace mt;

namespace {

MenuNode leaf(std::string id) {
    MenuNode node;
    node.id = node.action = std::move(id);
    return node;
}

MenuNode group(int count, std::string id = "group") {
    MenuNode node;
    node.id = std::move(id);
    for (int i = 0; i < count; ++i) node.children.push_back(leaf(node.id + std::to_string(i)));
    return node;
}

MenuNode sample() {
    auto root = group(6, "root");
    root.children[1] = group(5, "sub");
    root.children[1].children[2] = group(3, "deep");
    root.children[2] = group(2, "other");
    return root;
}

bool close(float left, float right) { return std::fabs(left - right) < 0.01f; }

PointF at(float radius, float angle) { return polar(radius, angle); }

}

MT_TEST(radial_ring_covers_circle_from_twelve) {
    const RadialMetrics metrics;
    for (int count = 1; count <= 8; ++count) {
        const auto layout = layoutRadial(group(count), metrics, {});
        MT_EQ(layout.inner.size(), static_cast<std::size_t>(count));
        float total = 0;
        for (const auto& sector : layout.inner) total += sector.sweep;
        MT_CHECK(close(total, 360));
        MT_CHECK(close(layout.inner.front().angle(), 0));
        for (int i = 0; i < count; ++i) {
            const auto hit = hitTest(layout, at(80, 360.0f / static_cast<float>(count) * static_cast<float>(i)));
            MT_CHECK(hit.path == MenuPath{i});
        }
        for (int angle = 0; angle < 360; ++angle) MT_CHECK(!hitTest(layout, at(90, static_cast<float>(angle))).path.empty());
    }
}

MT_TEST(radial_centre_and_outside) {
    const auto layout = layoutRadial(group(4), {}, {});
    MT_CHECK(hitTest(layout, {0, 0}).centre);
    MT_CHECK(hitTest(layout, at(35, 200)).centre);
    MT_CHECK(!hitTest(layout, at(37, 200)).centre);
    MT_CHECK(hitTest(layout, at(900, 90)).path == MenuPath{1});
}

MT_TEST(radial_fan_is_centred_and_wide_enough) {
    const RadialMetrics metrics;
    for (int count = 1; count <= 8; ++count) {
        auto root = group(6);
        root.children[2] = group(count, "fan");
        const auto layout = layoutRadial(root, metrics, {2});
        MT_EQ(layout.fan.size(), static_cast<std::size_t>(count));
        const float first = layout.fan.front().start;
        const float last = layout.fan.back().start + layout.fan.back().sweep;
        MT_CHECK(close((first + last) / 2, layout.inner[2].angle()));
        MT_CHECK(last - first < 360);
        for (const auto& sector : layout.fan) {
            MT_CHECK(sector.sweep >= 24);
            MT_CHECK(hitTest(layout, at(metrics.fanStart() + 20, sector.angle())).path == sector.path);
        }
    }
}

MT_TEST(radial_more_holds_overflow) {
    const auto root = paginate(group(20), 8, 8);
    MT_EQ(root.children.size(), 8U);
    const auto& more = root.children.back();
    MT_EQ(more.id, std::string("ui.more"));
    MT_EQ(more.children.size(), 8U);
    MT_EQ(more.children.back().children.size(), 6U);
    MT_EQ(more.children.back().children.back().id, std::string("group19"));
    MT_EQ(paginate(group(8), 8, 8).children.back().id, std::string("group7"));
}

MT_TEST(radial_centre_stays_on_monitor) {
    const RectF monitor{-1920, 0, 0, 1080};
    const auto corner = fitCenter({-1919, 1}, 200, monitor);
    MT_CHECK(close(corner.x, -1720) && close(corner.y, 200));
    const auto opposite = fitCenter({-1, 1079}, 200, monitor);
    MT_CHECK(close(opposite.x, -200) && close(opposite.y, 880));
    const auto inside = fitCenter({-900, 500}, 200, monitor);
    MT_CHECK(close(inside.x, -900) && close(inside.y, 500));
    MT_CHECK(close(fitCenter({10, 10}, 200, {0, 0, 300, 1000}).x, 150));
}

MT_TEST(panel_stays_in_work_area) {
    const RectF work{0, 0, 1280, 680};
    for (const auto anchor : {PointF{0, 0}, PointF{1279, 679}, PointF{640, 340}, PointF{0, 679}}) {
        for (const bool centered : {false, true}) {
            for (const bool morph : {false, true}) {
                const auto rect = placePanel(anchor, {520, 420}, work, centered, morph);
                MT_CHECK(rect.left >= 8 && rect.top >= 8 && rect.right <= 1272 && rect.bottom <= 672);
                MT_CHECK(close(rect.right - rect.left, 520) && close(rect.bottom - rect.top, 420));
            }
        }
    }
}

MT_TEST(radial_dock_is_reached_by_pointer_release_and_keyboard) {
    const RadialMetrics metrics;
    const PointF inside{180, 176};
    const auto place = radialDock(metrics);
    MT_CHECK(place.right <= metrics.outerRadius() && place.bottom <= metrics.outerRadius());
    for (const bool hold : {false, true}) {
        RadialState state(sample(), metrics, hold);
        MT_CHECK(state.hit(inside).path != dockPath);
        state.dock = place;
        MT_CHECK(state.hit({place.left + 2, place.top + 2}).path != dockPath);
        state.pointer(inside, 10);
        MT_CHECK(state.hover.path == dockPath);
        MT_CHECK(state.select(state.hit(inside)).effect == SelectionEffect::Run);
        if (hold) {
            const auto quick = state.release(inside, 20, false);
            MT_CHECK(quick.effect == SelectionEffect::Activate);
            state.hold = true;
            const auto chosen = state.release(inside, 1000);
            MT_CHECK(chosen.effect == SelectionEffect::Run && chosen.path == dockPath);
        }
    }
    RadialState state(sample(), metrics, false);
    state.dock = place;
    state.step(-1);
    MT_CHECK(state.focus == dockPath);
    MT_CHECK(state.enter().path == dockPath);
    state.step(1);
    MT_CHECK(state.focus == MenuPath{0});
}

MT_TEST(panel_dock_takes_part_in_keyboard_movement) {
    PanelState state;
    state.moveList(-1, 12, true);
    MT_EQ(state.selected, dockRow);
    state.moveList(-1, 12, true);
    MT_EQ(state.selected, 11);
    state.moveList(1, 12, true);
    state.moveList(1, 12, true);
    MT_EQ(state.selected, 0);
    state.moveList(1, 0, true);
    MT_EQ(state.selected, dockRow);
    state.selected = 5;
    state.moveGrid(0, 1, 9, true);
    MT_EQ(state.selected, dockRow);
    state.moveGrid(0, -1, 9, true);
    MT_EQ(state.selected, 8);
}

MT_TEST(hold_outward_opens_and_inward_closes) {
    RadialState state(sample(), {}, true);
    state.pointer(at(80, 60), 0);
    MT_CHECK(state.fan.empty());
    state.pointer(at(130, 60), 10);
    MT_CHECK(state.fan == MenuPath{1});
    state.pointer(at(160, 60), 20);
    MT_EQ(state.hover.path.size(), 2U);
    state.pointer(at(80, 120), 30);
    MT_CHECK(state.fan.empty());
}

MT_TEST(dwell_opens_and_centre_closes) {
    RadialState state(sample(), {}, true);
    state.pointer(at(80, 60), 0);
    state.pointer(at(80, 60), 219);
    MT_CHECK(state.fan.empty());
    state.pointer(at(80, 60), 220);
    MT_CHECK(state.fan == MenuPath{1});
    state.pointer(at(0, 0), 230);
    MT_CHECK(state.fan == MenuPath{1});
    state.pointer(at(0, 0), 380);
    MT_CHECK(state.fan.empty());
}

MT_TEST(release_rules) {
    RadialState run(sample(), {}, true);
    const auto selected = run.release(at(80, 0), 0);
    MT_CHECK(selected.effect == SelectionEffect::Run && selected.path == MenuPath{0});

    RadialState cancel(sample(), {}, true);
    MT_CHECK(cancel.release({0, 0}, 0).effect == SelectionEffect::Cancel);

    RadialState submenu(sample(), {}, true);
    MT_CHECK(submenu.release(at(80, 60), 0).effect == SelectionEffect::Activate);
    MT_CHECK(!submenu.hold);
    MT_CHECK(submenu.fan == MenuPath{1});

    RadialState unseen(sample(), {}, true);
    MT_CHECK(unseen.release(at(160, 60), 0).effect == SelectionEffect::Activate);
    MT_CHECK(unseen.fan == MenuPath{1});

    auto root = sample();
    root.children[0].params = Json::Object{{"ui.disabled", "reason"}};
    RadialState disabled(root, {}, true);
    MT_CHECK(disabled.release(at(80, 0), 0).effect == SelectionEffect::Activate);
    MT_CHECK(disabled.select({{0}, false}).effect == SelectionEffect::None);
}

MT_TEST(third_level_and_back) {
    RadialState hold(sample(), {}, true);
    hold.pointer(at(130, 60), 0);
    const auto fan = hold.layout().fan;
    const auto change = hold.pointer(at(hold.metrics.outerRadius() + 1, fan[2].angle()), 10);
    MT_CHECK(change.effect == SelectionEffect::Recenter);
    MT_CHECK(hold.level == MenuPath({1, 2}));
    MT_EQ(hold.layout().inner.size(), 3U);
    MT_CHECK(hold.release(at(80, 0), 20).path == MenuPath({1, 2, 0}));

    RadialState click(sample(), {}, false);
    MT_CHECK(click.digit(2).effect == SelectionEffect::None);
    MT_CHECK(click.fan == MenuPath{1});
    click.digit(3);
    MT_CHECK(click.level == MenuPath({1, 2}));
    MT_CHECK(click.digit(1).path == MenuPath({1, 2, 0}));
    MT_CHECK(click.select({{}, true}).effect == SelectionEffect::None);
    MT_CHECK(click.level.empty());
    MT_CHECK(click.select({{}, true}).effect == SelectionEffect::Cancel);
}

MT_TEST(radial_keyboard) {
    RadialState state(sample(), {}, false);
    state.step(-1);
    MT_CHECK(state.focus == MenuPath{5});
    state.step(1);
    state.step(1);
    MT_CHECK(state.focus == MenuPath{1});
    state.enter();
    MT_CHECK(state.focus == MenuPath({1, 0}));
    state.back();
    MT_CHECK(state.focus == MenuPath{1} && state.fan.empty());
    MT_CHECK(state.digit(0).effect == SelectionEffect::None);
    MT_CHECK(state.digit(7).effect == SelectionEffect::None);
}

MT_TEST(panel_navigation) {
    PanelState list;
    list.moveList(-1, 14);
    MT_EQ(list.selected, 13);
    MT_EQ(list.first, 4);
    list.moveList(1, 14);
    MT_EQ(list.selected, 0);
    MT_EQ(list.first, 0);
    list.moveList(1, 0);
    MT_EQ(list.selected, 0);
    PanelState grid;
    grid.moveGrid(-1, 0, 6);
    MT_EQ(grid.selected, 0);
    grid.moveGrid(0, 1, 6);
    MT_EQ(grid.selected, 4);
    grid.moveGrid(1, 0, 6);
    grid.moveGrid(1, 0, 6);
    MT_EQ(grid.selected, 5);
}

MT_TEST(search_ranks_and_layout) {
    std::vector<SearchEntry> entries;
    const auto add = [&](std::wstring title, std::wstring alternate, std::vector<std::wstring> keywords, int recent = 0) {
        SearchEntry entry;
        entry.title = std::move(title);
        entry.alternate = std::move(alternate);
        entry.keywords = std::move(keywords);
        entry.recent = recent;
        entries.push_back(std::move(entry));
    };
    add(L"нижний", L"lower", {L"строчные"});
    add(L"Строки", L"Lines", {});
    add(L"Склеить строки", L"Join lines", {});
    add(L"Конвертер", L"Convert", {});
    const auto lines = searchActions(L"стр", entries);
    MT_EQ(lines.size(), 3U);
    MT_EQ(lines[0].index, 1U);
    MT_CHECK(lines[0].emphasis == std::vector<unsigned>({0, 1, 2}));
    MT_EQ(lines[1].index, 2U);
    MT_EQ(lines[2].index, 0U);
    const auto layout = searchActions(L"rjyd", entries);
    MT_EQ(layout.size(), 1U);
    MT_EQ(layout[0].index, 3U);
    MT_EQ(searchActions(L"convert", entries).front().index, 3U);
    MT_CHECK(searchActions(L"щщщщ", entries).empty());
    entries[2].title = L"Строчка";
    entries[2].recent = 5;
    MT_EQ(searchActions(L"стр", entries).front().index, 2U);
}

MT_TEST(review_release_right_after_fan_opens_does_not_run_unseen_item) {
    RadialState state(sample(), {}, true);
    state.pointer({0, 0}, 0);
    state.pointer(at(150, 120), 16);
    MT_CHECK(state.fan == MenuPath{2});
    const auto released = state.release(at(150, 120), 20);
    MT_CHECK(released.effect == SelectionEffect::Activate);
}

MT_TEST(review_release_right_after_reroot_does_not_run_unseen_item) {
    RadialState state(sample(), {}, true);
    state.pointer(at(130, 60), 0);
    state.pointer(at(160, 60), 200);
    const auto fan = state.layout().fan;
    MT_CHECK(state.pointer(at(state.metrics.outerRadius() + 1, fan[2].angle()), 208).effect == SelectionEffect::Recenter);
    const auto released = state.release(at(45, fan[2].angle()), 214);
    MT_CHECK(released.effect != SelectionEffect::Run);
}

MT_TEST(review_reroot_survives_reading_the_new_ring) {
    RadialState state(sample(), {}, true);
    state.pointer(at(130, 60), 0);
    const auto fan = state.layout().fan;
    state.pointer(at(state.metrics.outerRadius() + 1, fan[2].angle()), 10);
    MT_CHECK(state.level == MenuPath({1, 2}));
    state.pointer({0, 0}, 20);
    state.pointer({0, 0}, 430);
    MT_CHECK(state.level == MenuPath({1, 2}));
}

MT_TEST(release_uses_the_time_of_the_release_not_of_the_timer) {
    for (const std::uint64_t opened : {1, 8, 16, 90}) {
        RadialState state(sample(), {}, true);
        state.pointer({0, 0}, 0);
        state.pointer(at(150, 120), opened);
        const auto fan = state.layout().fan;
        const auto target = at(150, fan[0].angle());
        for (const std::uint64_t released : {std::uint64_t{0}, opened, opened + 149}) {
            auto copy = state;
            const auto result = copy.release(target, released);
            MT_CHECK(result.effect == SelectionEffect::Activate);
            MT_CHECK(copy.fan == MenuPath{2} && copy.focus == fan[0].path);
        }
        const auto seen = state.release(target, opened + 150);
        MT_CHECK(seen.effect == SelectionEffect::Run && seen.path == fan[0].path);
    }
}

MT_TEST(release_after_reroot_opens_the_level) {
    RadialState state(sample(), {}, true);
    state.pointer(at(130, 60), 0);
    const auto fan = state.layout().fan;
    MT_CHECK(state.pointer(at(state.metrics.outerRadius() + 1, fan[2].angle()), 400).effect == SelectionEffect::Recenter);
    for (const std::uint64_t released : {390, 400, 549}) {
        for (const auto point : {PointF{}, at(80, 0)}) {
            auto copy = state;
            MT_CHECK(copy.release(point, released).effect == SelectionEffect::Activate);
            MT_CHECK(copy.level == MenuPath({1, 2}) && !copy.hold);
        }
    }
    MT_CHECK(state.release(at(80, 0), 550).effect == SelectionEffect::Run);
}

MT_TEST(centre_goes_back_only_after_the_pointer_left_it) {
    RadialState state(sample(), {}, true);
    state.pointer(at(130, 60), 0);
    const auto fan = state.layout().fan;
    state.pointer(at(state.metrics.outerRadius() + 1, fan[2].angle()), 10);
    state.pointer({0, 0}, 20);
    state.pointer({0, 0}, 5000);
    MT_CHECK(state.level == MenuPath({1, 2}));
    state.pointer(at(80, 0), 5010);
    state.pointer({0, 0}, 5020);
    state.pointer({0, 0}, 5419);
    MT_CHECK(state.level == MenuPath({1, 2}));
    state.pointer({0, 0}, 5420);
    MT_CHECK(state.level.empty());
}

MT_TEST(click_mode_accepts_only_drawn_shapes) {
    RadialState state(sample(), {}, false);
    MT_CHECK(state.hit({0, 0}).centre);
    MT_CHECK(state.hit(at(80, 0)).path == MenuPath{0});
    MT_CHECK(state.hit(at(170, 60)) == HitResult{});
    MT_CHECK(state.select(state.hit(at(170, 60))).effect == SelectionEffect::Cancel);
    state.digit(2);
    const auto fan = state.layout().fan;
    MT_CHECK(state.hit(at(170, fan[1].angle())).path == fan[1].path);
    MT_CHECK(state.hit(at(170, fan[0].start - 5)) == HitResult{});
    MT_CHECK(state.hit(at(state.metrics.fanEnd() + 1, fan[1].angle())) == HitResult{});
    MT_CHECK(state.select(state.hit(at(900, 0))).effect == SelectionEffect::Cancel);
    state.hold = true;
    MT_CHECK(state.hit(at(900, 180)).path == MenuPath{3});
}

MT_TEST(replaced_menu_keeps_the_place_and_waits_before_running) {
    RadialState state(sample(), {}, true);
    state.pointer({0, 0}, 0);
    state.replace(sample(), 100);
    MT_CHECK(state.settled(100));
    state.replace(group(4, "late"), 1000);
    MT_EQ(state.layout().inner.size(), 4U);
    MT_CHECK(state.focus == MenuPath{0});
    auto early = state;
    MT_CHECK(early.release(at(80, 0), 1149).effect == SelectionEffect::Activate);
    auto centre = state;
    MT_CHECK(centre.release({0, 0}, 1010).effect == SelectionEffect::Cancel);
    MT_CHECK(state.release(at(80, 0), 1150).effect == SelectionEffect::Run);

    RadialState click(sample(), {}, false);
    click.digit(2);
    click.step(1);
    const auto focus = click.focus;
    auto changed = sample();
    changed.children[4] = leaf("changed");
    click.replace(changed, 5);
    MT_CHECK(click.fan == MenuPath{1} && click.focus == focus && !click.settled(100));
    click.replace(group(2, "other"), 10);
    MT_CHECK(click.fan.empty() && click.level.empty() && click.focus == MenuPath{0});
    click.replace(MenuNode{}, 20);
    MT_CHECK(click.enter().effect == SelectionEffect::None);
}

MT_TEST(menu_shrinks_to_the_work_area) {
    MT_CHECK(close(fitScale({400, 400}, {1920, 1040}, 1.5f), 1.5f));
    MT_CHECK(close(fitScale({400, 400}, {1280, 480}, 1.5f), 1.2f));
    MT_CHECK(close(fitScale({400, 200}, {300, 480}, 1.5f), 0.75f));
}

MT_TEST(hover_mark_is_visible_on_the_surface) {
    Theme theme{};
    theme.surface = 0x1F1A2B;
    theme.surfaceHover = 0x2E2A40;
    theme.accentFill = 0x3A2A60;
    theme.accentFg = 0xB9A5FF;
    MT_CHECK(accentMark(theme, theme.surfaceHover) == theme.accentFg);
    theme.accentFill = 0x9C80FF;
    MT_CHECK(accentMark(theme, theme.surfaceHover) == theme.accentFill);
    MT_CHECK(contrastRatio(0, 0xFFFFFF) > 20.9 && contrastRatio(0x777777, 0x777777) < 1.01);
}

MT_TEST(high_contrast_hover_is_inverted) {
    const auto theme = contrastTheme({}, {0x000000, 0xFFFFFF, 0x3FF23F, 0x1AEBFF, 0x000000});
    MT_CHECK(theme.surfaceHover != theme.surface);
    const auto active = activeTheme(theme, true);
    MT_CHECK(contrastRatio(active.text, theme.surfaceHover) >= 4.5);
    MT_CHECK(contrastRatio(accentMark(active, theme.surfaceHover), theme.surfaceHover) >= 3);
    MT_CHECK(activeTheme(theme, false).text == theme.text);
}
