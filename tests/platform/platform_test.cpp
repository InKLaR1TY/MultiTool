#include "test.h"
#include "platform_internal.h"

#include <algorithm>

using namespace mt::platform;

MT_TEST(copy_releases_held_modifiers_without_resynthesizing_them) {
    constexpr ULONG_PTR tag = 0x1234;
    const auto batch = chordInputs(Chord::Copy, 1, {true, true, false, true, false, true, true}, tag);
    const std::array<WORD, 11> expected{0xE8, 0xE8, VK_LSHIFT, VK_RSHIFT, VK_RCONTROL, VK_RMENU, VK_LWIN,
        VK_LCONTROL, VK_INSERT, VK_INSERT, VK_LCONTROL};
    MT_EQ(batch.size(), expected.size());
    for (std::size_t index = 0; index < batch.size(); ++index) {
        MT_EQ(batch[index].ki.wVk, expected[index]);
        MT_EQ(batch[index].ki.dwExtraInfo, tag);
        MT_EQ(!!(batch[index].ki.dwFlags & KEYEVENTF_KEYUP), (index >= 1 && index < 7) || index >= 9);
    }
    MT_CHECK(batch[5].ki.dwFlags & KEYEVENTF_EXTENDEDKEY);
}

MT_TEST(user_copies_are_told_from_other_input) {
    const auto of = [](std::initializer_list<int> keys) { return classifyInput(std::vector<int>(keys)); };
    MT_CHECK(of({VK_CONTROL, 'C'}) == UserInput::Copy);
    MT_CHECK(of({VK_CONTROL, 'X'}) == UserInput::Copy);
    MT_CHECK(of({VK_CONTROL, VK_INSERT}) == UserInput::Copy);
    MT_CHECK(of({VK_SHIFT, VK_DELETE}) == UserInput::Copy);
    MT_CHECK(of({VK_LBUTTON}) == UserInput::Other);
    MT_CHECK(of({VK_RETURN}) == UserInput::Other);
    MT_CHECK(of({VK_APPS}) == UserInput::Other);
    MT_CHECK(of({}) == UserInput::None);
    MT_CHECK(of({'C'}) == UserInput::None);
    MT_CHECK(of({VK_CONTROL}) == UserInput::None);
    MT_CHECK(of({VK_DELETE}) == UserInput::None);
}

MT_TEST(only_alt_and_win_need_a_neutral_key_before_release) {
    for (std::size_t index = 0; index < KeyState{}.size(); ++index) {
        KeyState held{};
        held[index] = true;
        const auto batch = chordInputs(Chord::Paste, 1, held, 0x1234);
        MT_EQ(batch[0].ki.wVk == 0xE8, index >= 4);
    }
}

MT_TEST(every_key_carries_a_scan_code) {
    for (const auto chord : {Chord::Copy, Chord::CopyFallback, Chord::Paste, Chord::LastWord, Chord::Collapse,
        Chord::Delete, Chord::SelectLeft, Chord::SelectRight}) {
        for (const auto& input : chordInputs(chord, 1, {}, 0x1234)) MT_CHECK(input.ki.wScan != 0);
    }
}

MT_TEST(embedded_terminals_and_code_editors_are_recognized) {
    MT_CHECK(elementKind(L"xterm-helper-textarea") == ElementKind::Terminal);
    MT_CHECK(elementKind(L"inputarea monaco-mouse-cursor-text") == ElementKind::HiddenSelection);
    MT_CHECK(elementKind(L"native-edit-context") == ElementKind::HiddenSelection);
    MT_CHECK(elementKind(L"TermControl") == ElementKind::Terminal);
    MT_CHECK(elementKind(L"Microsoft.Terminal.Wpf.TerminalControl") == ElementKind::Terminal);
    MT_CHECK(elementKind(L"JediTermWidget") == ElementKind::Terminal);
    MT_CHECK(elementKind(L"_WwG") == ElementKind::Ordinary);
    MT_CHECK(elementKind(L"") == ElementKind::Ordinary);
}

MT_TEST(moving_left_holds_no_modifier) {
    const auto inputs = chordInputs(Chord::Left, 3, {}, 1);
    MT_EQ(inputs.size(), 6u);
    for (const auto& input : inputs) MT_EQ(input.ki.wVk, VK_LEFT);
}

MT_TEST(control_c_is_only_the_fallback_chord) {
    const auto has = [](mt::platform::Chord chord, WORD key) {
        const auto inputs = chordInputs(chord, 1, {}, 1);
        return std::ranges::any_of(inputs, [=](const INPUT& input) { return input.ki.wVk == key; });
    };
    MT_CHECK(has(Chord::Copy, VK_INSERT) && !has(Chord::Copy, 'C'));
    MT_CHECK(has(Chord::CopyFallback, 'C') && !has(Chord::CopyFallback, VK_INSERT));
    MT_CHECK(chordInputs(Chord::Copy, 1, {}, 1)[1].ki.dwFlags & KEYEVENTF_EXTENDEDKEY);
}

MT_TEST(terminals_and_remote_desktops_are_always_excluded) {
    const mt::Json none, custom = mt::Json::Array{"Mine.exe"}, empty = mt::Json::Array{};
    for (const auto name : {L"cmd.exe", L"OpenConsole.exe", L"WindowsTerminal.exe", L"alacritty.exe", L"wezterm-gui.exe",
        L"Hyper.exe", L"Tabby.exe", L"mintty.exe", L"putty.exe", L"kitty.exe", L"SecureCRT.exe", L"Xshell.exe",
        L"MobaXterm_Personal_24.2.exe", L"mstsc.exe", L"msrdc.exe", L"vmconnect.exe", L"TeamViewer.exe", L"AnyDesk.exe",
        L"rustdesk.exe", L"VirtualBoxVM.exe", L"vmware.exe", L"vmplayer.exe", L"PWSH.EXE"}) {
        MT_CHECK(mt::isExcludedProcess(name, none));
        MT_CHECK(mt::isExcludedProcess(name, empty));
        MT_CHECK(mt::isExcludedProcess(name, custom));
    }
    MT_CHECK(mt::isExcludedProcess(L"mine.exe", custom));
    MT_CHECK(!mt::isExcludedProcess(L"mine.exe", empty));
    for (const auto name : {L"notepad.exe", L"Code.exe", L"WINWORD.EXE", L""}) MT_CHECK(!mt::isExcludedProcess(name, custom));
}

MT_TEST(last_word_reaches_back_to_whitespace) {
    MT_CHECK(lastWord(L"first hf,jnf") == L"hf,jnf");
    MT_CHECK(lastWord(L"hf,jnf") == L"hf,jnf");
    MT_CHECK(lastWord(L"a [jhjij;'\\") == L"[jhjij;'\\");
    MT_CHECK(lastWord(L"first ghbdtn!  ") == L"ghbdtn!  ");
    MT_CHECK(lastWord(L"line\r\nghbdtn") == L"ghbdtn");
    MT_CHECK(lastWord(L"cell\tghbdtn") == L"ghbdtn");
    for (const auto text : {L"", L"  ", L"line\r\n", L"cell\t", L"line\r  "}) MT_CHECK(lastWord(text).empty());
    MT_CHECK(lastWord(std::wstring(wordLimit, L'a')).empty());
}

MT_TEST(copied_pictures_and_tables_are_recognized) {
    MT_CHECK(htmlHasObjects("<html><body><!--StartFragment--><p>a<IMG src=x></p><!--EndFragment-->"));
    MT_CHECK(htmlHasObjects("<table><!--StartFragment--><td>1</td><!--EndFragment--></table>"));
    MT_CHECK(!htmlHasObjects("<table><td><!--StartFragment--><b>1</b><!--EndFragment--></td></table>"));
    MT_CHECK(!htmlHasObjects("<!--StartFragment--><trim>1 < 2</trim><i>text</i><!--EndFragment-->"));
    MT_CHECK(rtfHasObjects("{\\rtf1 a{\\pict\\wmetafile8 00}}"));
    MT_CHECK(rtfHasObjects("{\\rtf1\\trowd\\cellx100 a\\cell\\row}"));
    MT_CHECK(!rtfHasObjects("{\\rtf1\\b bold\\b0\\picture}"));
}

MT_TEST(processes_above_our_integrity_are_refused) {
    MT_CHECK(canAccess(GetCurrentProcessId()));
    MT_CHECK(!canAccess(4));
    MT_CHECK(!canAccess(0));
}

MT_TEST(last_word_releases_physically_held_shift_and_neutralizes_synthetic_chord) {
    const auto batch = chordInputs(Chord::LastWord, 1, {true}, 0x1234);
    MT_EQ(batch.size(), 7U);
    MT_EQ(batch[0].ki.wVk, VK_LSHIFT);
    MT_CHECK(batch[0].ki.dwFlags & KEYEVENTF_KEYUP);
    MT_EQ(batch[1].ki.wVk, VK_LCONTROL);
    MT_EQ(batch[2].ki.wVk, VK_LSHIFT);
    MT_EQ(batch[3].ki.wVk, VK_LEFT);
    MT_CHECK(!(batch[2].ki.dwFlags & KEYEVENTF_KEYUP));
    MT_CHECK(batch[5].ki.dwFlags & KEYEVENTF_KEYUP);
    MT_CHECK(batch[6].ki.dwFlags & KEYEVENTF_KEYUP);
}

MT_TEST(partial_input_releases_only_accepted_synthetic_presses) {
    const auto batch = chordInputs(Chord::Paste, 1, {true, true}, 0x1234);
    MT_CHECK(releasePartial(batch, 1).empty());
    const auto pending = releasePartial(batch, 4);
    MT_EQ(pending.size(), 2U);
    MT_EQ(pending[0].ki.wVk, 'V');
    MT_EQ(pending[1].ki.wVk, VK_LCONTROL);
    MT_CHECK(pending[0].ki.dwFlags & KEYEVENTF_KEYUP);
    MT_CHECK(pending[1].ki.dwFlags & KEYEVENTF_KEYUP);
    MT_CHECK(releasePartial(batch, batch.size()).empty());
}

MT_TEST(late_replies_are_dropped_and_same_query_can_recover) {
    const auto gate = std::make_shared<std::promise<void>>();
    const auto released = gate->get_future().share();
    const auto query = [released] {
        released.wait();
        return 17;
    };
    const auto late = queryUntil(Clock::now() + 20ms, query);
    const auto concurrent = queryUntil(Clock::now() + 100ms, query);
    gate->set_value();
    MT_CHECK(!late);
    MT_CHECK(!concurrent);
    std::optional<int> recovered;
    const auto deadline = Clock::now() + 500ms;
    do {
        recovered = queryUntil(deadline, query);
        if (!recovered) std::this_thread::sleep_for(1ms);
    } while (!recovered && Clock::now() < deadline);
    MT_EQ(recovered, 17);
}

MT_TEST(next_query_waits_for_a_late_one) {
    const auto query = [] {
        std::this_thread::sleep_for(60ms);
        return 5;
    };
    MT_CHECK(!queryUntil(Clock::now() + 10ms, query));
    MT_EQ(queryUntil(Clock::now() + 5s, query), 5);
}
