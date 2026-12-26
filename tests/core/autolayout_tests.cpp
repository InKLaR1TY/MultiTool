#include "core/autolayout.h"
#include "test.h"

#include <windows.h>

using namespace mt;
using namespace mt::core;

namespace {

struct Typing {
    AutoLayout state{47};
    TypingAction action;
    TypingLayout layout = TypingLayout::English;
    std::uint64_t time = 1000, sequence = 0;

    void key(unsigned vk, unsigned scan = 0, unsigned flags = 0, bool injected = false) {
        state.key({vk, scan, flags, injected, false, layout, time += 20, ++sequence}, action);
    }

    void wrong(unsigned first = 0, unsigned rest = 0) {
        key('G', 34, first);
        key('H', 35, rest);
        key('B', 48, rest);
        key('D', 32, rest);
        key('T', 20, rest);
        key('N', 49, rest);
    }

    void type(std::wstring_view text) {
        constexpr std::wstring_view keys = L"QWERTYUIOPASDFGHJKLZXCVBNM";
        constexpr unsigned scans[] = {16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 30, 31, 32, 33, 34, 35, 36, 37, 38, 44, 45, 46, 47, 48, 49, 50};
        for (const auto ch : text) {
            if (ch == L' ') key(VK_SPACE);
            else if (ch == L',') key(VK_OEM_COMMA, 51);
            else if (ch == L'.') key(VK_OEM_PERIOD, 52);
            else if (ch == L';') key(VK_OEM_1, 39);
            else {
                const auto at = keys.find(static_cast<wchar_t>(ch - L'a' + L'A'));
                key(keys[at], scans[at]);
            }
        }
    }

    void apply() {
        state.complete(action, sequence, true);
        layout = action.layout;
    }
};

}

MT_TEST(autolayout_replaces_at_space_then_undoes_and_ignores_the_word) {
    Typing t;
    t.state.access(TypingAccess::Allowed);
    t.wrong();
    MT_EQ(t.action.change, TypingChange::None);
    t.key(VK_SPACE);
    MT_EQ(t.action.change, TypingChange::Replace);
    MT_EQ(t.action.erase, 7u);
    MT_EQ(t.action.layout, TypingLayout::Russian);
    MT_CHECK(t.action.text.view() == L"привет ");
    t.apply();
    t.key(VK_BACK);
    MT_EQ(t.action.change, TypingChange::Undo);
    MT_EQ(t.action.erase, 6u);
    MT_CHECK(t.action.text.view() == L"ghbdtn ");
    t.apply();
    t.wrong(TypingShift);
    t.key(VK_SPACE);
    MT_EQ(t.action.change, TypingChange::None);
}

MT_TEST(autolayout_discards_a_fix_if_typing_overtakes_it) {
    Typing t;
    t.state.access(TypingAccess::Allowed);
    t.wrong();
    t.key(VK_SPACE);
    MT_EQ(t.action.change, TypingChange::Replace);
    t.state.complete(t.action, t.sequence + 1, false);
    MT_CHECK(!t.state.pending());
    t.key('W', 17);
    t.key(VK_BACK);
    MT_EQ(t.action.change, TypingChange::None);
}

MT_TEST(autolayout_hotkey_undo_restores_both_word_and_punctuation) {
    Typing t;
    t.state.access(TypingAccess::Allowed);
    t.wrong();
    t.key(VK_OEM_COMMA, 51);
    t.key(VK_SPACE);
    MT_CHECK(t.action.text.view() == L"привет, ");
    t.apply();
    t.key(VK_LSHIFT, 42, TypingShift);
    t.state.hotkey(t.layout, t.time + 20, ++t.sequence, t.action);
    MT_EQ(t.action.change, TypingChange::Undo);
    MT_EQ(t.action.erase, 8u);
    MT_CHECK(t.action.text.view() == L"ghbdtn, ");
    t.apply();
    t.wrong();
    t.key('1', 2, TypingShift);
    t.key(VK_SPACE);
    MT_EQ(t.action.change, TypingChange::None);
}

MT_TEST(autolayout_preserves_shift_caps_lock_and_layout_punctuation) {
    Typing t;
    t.state.access(TypingAccess::Allowed);
    t.wrong(TypingShift);
    t.key(VK_SPACE);
    MT_CHECK(t.action.text.view() == L"Привет ");
    t.key(VK_CAPITAL);
    t.wrong(TypingCaps, TypingCaps);
    t.key(VK_SPACE, 0, TypingCaps);
    MT_CHECK(t.action.text.view() == L"ПРИВЕТ ");
    t.key(VK_OEM_3, 41);
    t.key('K', 37);
    t.key('R', 19);
    t.key('F', 33);
    t.key(VK_SPACE);
    MT_CHECK(t.action.text.view() == L"ёлка ");
}

MT_TEST(autolayout_focus_mouse_navigation_shortcuts_and_timeout_wipe_input) {
    for (int reason = 0; reason < 6; ++reason) {
        Typing t;
        t.state.access(TypingAccess::Allowed);
        t.wrong();
        if (reason == 0) t.state.focus();
        if (reason == 1) t.state.mouse();
        if (reason == 2) t.key(VK_LEFT);
        if (reason == 3) t.key('A', 30, TypingShortcut);
        if (reason == 4) t.state.idle(t.time + typingTimeout);
        if (reason == 5) t.key(VK_RETURN);
        MT_CHECK(!t.state.pending());
        if (reason == 0) t.state.access(TypingAccess::Allowed, false);
        t.key(VK_SPACE);
        MT_EQ(t.action.change, TypingChange::None);
    }
}

MT_TEST(autolayout_leaves_the_tail_of_a_word_after_returning_to_the_field) {
    Typing t;
    t.state.access(TypingAccess::Allowed);
    t.state.focus();
    t.state.access(TypingAccess::Allowed, false);
    t.wrong();
    t.key(VK_SPACE);
    MT_EQ(t.action.change, TypingChange::None);
    t.wrong();
    t.key(VK_SPACE);
    MT_EQ(t.action.change, TypingChange::Replace);
}

MT_TEST(autolayout_fixes_the_first_word_once_the_text_before_the_caret_is_known) {
    for (const std::wstring_view seen : {L"ghbdtn", L"gh", L"раньше ghbd", L"строка\nghbdtn", L"a\u00a0ghbdtn"}) {
        Typing t;
        t.state.access(TypingAccess::Allowed);
        t.state.mouse();
        t.wrong();
        MT_CHECK(t.state.unverified());
        t.state.before(seen);
        t.key(VK_SPACE);
        MT_EQ(t.action.change, TypingChange::Replace);
    }
    for (const std::wstring_view seen : {L"", L"xghbdtn", L"другое", L" g", L"-ghbd"}) {
        Typing t;
        t.state.access(TypingAccess::Allowed);
        t.state.mouse();
        t.wrong();
        t.state.before(seen);
        t.key(VK_SPACE);
        MT_EQ(t.action.change, TypingChange::None);
    }
}

MT_TEST(autolayout_survives_corrections_and_retyping_with_backspace) {
    Typing t;
    t.state.access(TypingAccess::Allowed);
    t.wrong();
    t.key('Y', 21);
    t.key(VK_BACK);
    t.key(VK_SPACE);
    MT_CHECK(t.action.text.view() == L"привет ");
    t.apply();
    t.layout = TypingLayout::English;
    t.key('G', 34);
    for (int i = 0; i < 9; ++i) t.key(VK_BACK);
    t.wrong();
    MT_CHECK(t.state.unverified());
    t.state.before(L"ghbdtn");
    t.key(VK_SPACE);
    MT_EQ(t.action.change, TypingChange::Replace);
}

MT_TEST(autolayout_keeps_the_word_when_the_field_reports_focus_again) {
    Typing t;
    t.state.access(TypingAccess::Allowed);
    t.key('G', 34);
    t.key('H', 35);
    t.state.focus(true);
    t.state.access(TypingAccess::Checking);
    t.key('B', 48);
    t.key('D', 32);
    t.state.access(TypingAccess::Allowed, false);
    t.key('T', 20);
    t.key('N', 49);
    t.state.before(L"ghbdtn");
    t.key(VK_SPACE);
    MT_CHECK(t.action.text.view() == L"привет ");
    t.apply();
    t.state.focus(true);
    t.state.access(TypingAccess::Checking);
    t.state.access(TypingAccess::Allowed, false);
    t.key(VK_BACK);
    MT_EQ(t.action.change, TypingChange::Undo);
    t.state.focus(true);
    t.state.access(TypingAccess::Checking);
    t.wrong();
    t.state.access(TypingAccess::Blocked);
    MT_CHECK(!t.state.pending());
}

MT_TEST(autolayout_caps_lock_covers_letters_on_punctuation_keys) {
    Typing t;
    t.state.access(TypingAccess::Allowed);
    t.key(VK_OEM_4, 26, TypingCaps);
    t.key('J', 36, TypingCaps);
    t.key('H', 35, TypingCaps);
    t.key('J', 36, TypingCaps);
    t.key('I', 23, TypingCaps);
    t.key('J', 36, TypingCaps);
    t.key(VK_SPACE, 0, TypingCaps);
    MT_CHECK(t.action.text.view() == L"ХОРОШО ");
    t.apply();
    t.key(VK_BACK);
    MT_CHECK(t.action.text.view() == L"[JHJIJ ");
}

MT_TEST(autolayout_waits_for_password_verdict_and_ignores_injected_events) {
    Typing t;
    t.wrong();
    t.state.access(TypingAccess::Allowed);
    t.key(VK_SPACE);
    MT_EQ(t.action.change, TypingChange::None);
    t.wrong();
    t.key(VK_BACK, 0, 0, true);
    t.key('J', 36, 0, true);
    t.key(VK_SPACE);
    MT_EQ(t.action.change, TypingChange::Replace);
    t.apply();
    t.state.access(TypingAccess::Blocked);
    t.key(VK_BACK);
    MT_EQ(t.action.change, TypingChange::None);
    t.wrong();
    MT_CHECK(!t.state.pending());
}

MT_TEST(autolayout_skips_unresolved_layout_and_modified_separators) {
    Typing t;
    t.state.access(TypingAccess::Allowed);
    t.wrong();
    t.key(VK_SPACE, 0, TypingShift);
    MT_EQ(t.action.change, TypingChange::None);
    t.key(VK_SPACE);
    t.wrong();
    t.layout = TypingLayout::Unknown;
    t.key(VK_SPACE);
    MT_EQ(t.action.change, TypingChange::None);
}

MT_TEST(autolayout_fixes_short_words_together_with_the_next_one) {
    Typing t;
    t.state.access(TypingAccess::Allowed);
    t.type(L"f ");
    MT_EQ(t.action.change, TypingChange::None);
    t.type(L"byjulf ");
    MT_EQ(t.action.change, TypingChange::Replace);
    MT_EQ(t.action.erase, 9u);
    MT_CHECK(t.action.text.view() == L"а иногда ");
    t.apply();
    t.key(VK_BACK);
    MT_EQ(t.action.erase, 8u);
    MT_CHECK(t.action.text.view() == L"f byjulf ");
    t.apply();
    t.type(L"f byjulf ");
    MT_EQ(t.action.change, TypingChange::None);

    t.type(L"jy ");
    MT_EQ(t.action.change, TypingChange::None);
    t.type(L"yt ");
    MT_EQ(t.action.change, TypingChange::Replace);
    MT_CHECK(t.action.text.view() == L"он не ");
}

MT_TEST(autolayout_forgets_short_words_when_the_place_or_the_language_changes) {
    for (int reason = 0; reason < 5; ++reason) {
        Typing t;
        t.state.access(TypingAccess::Allowed);
        t.type(L"f ");
        MT_CHECK(t.state.pending());
        if (reason == 0) t.type(L"file ");
        if (reason == 1) t.key(VK_RETURN);
        if (reason == 2) {
            t.state.mouse();
            t.type(L"b");
            t.state.before(L"b");
            t.type(L"yjulf ");
            MT_CHECK(t.action.text.view() == L"иногда ");
            continue;
        }
        if (reason == 3) {
            t.state.focus(true);
            t.state.access(TypingAccess::Checking);
            t.state.access(TypingAccess::Allowed, false);
            t.type(L"b");
            t.state.before(L"xf b");
            t.type(L"yjulf ");
            MT_CHECK(t.action.text.view() == L"а иногда ");
            continue;
        }
        if (reason == 4) {
            t.state.focus(true);
            t.state.access(TypingAccess::Checking);
            t.state.access(TypingAccess::Allowed, false);
            t.type(L"b");
            t.state.before(L"g b");
            t.type(L"yjulf ");
            MT_CHECK(t.action.text.view() == L"иногда ");
            continue;
        }
        t.type(L"byjulf ");
        MT_CHECK(t.action.text.view() == L"иногда ");
    }
}

MT_TEST(autolayout_leaves_single_letters_and_commands_alone) {
    for (const std::wstring_view text : {L"a b c d e f g ", L"cd src ", L"b c d make ", L"ls lf ", L"git push ", L"f file ", L"rect dib "}) {
        Typing t;
        t.state.access(TypingAccess::Allowed);
        for (const auto ch : text) {
            t.type(std::wstring_view(&ch, 1));
            MT_EQ(t.action.change, TypingChange::None);
        }
    }
}

MT_TEST(autolayout_keeps_long_runs_inside_the_buffer) {
    Typing t;
    t.state.access(TypingAccess::Allowed);
    for (int i = 0; i < 200; ++i) {
        t.type(L"f ");
        MT_EQ(t.action.change, TypingChange::None);
    }
    t.type(L"ghjuhfvvbhjdfybt ");
    MT_CHECK(t.action.change == TypingChange::Replace && t.action.text.size <= 64);
    MT_CHECK(t.action.text.view().ends_with(L" программирование "));
    MT_EQ(t.action.erase, t.action.text.size);
}
