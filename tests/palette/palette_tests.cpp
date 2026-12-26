#include "model.h"
#include "options.h"
#include "ask_window.h"
#include "result_window.h"
#include "menu_window.h"
#include "startup.h"

#include "convert/tools.h"
#include "shared/i18n.h"
#include "shared/paths.h"
#include "shared/process_launch.h"
#include "shared/strings.h"
#include "test.h"

#include <algorithm>
#include <fstream>
#include <iostream>
#include <thread>

using namespace mt;
using namespace mt::palette;

namespace {

Json asset(const wchar_t* name) {
    const auto source = readFile(assetsDir() / L"defaults" / name);
    MT_CHECK(source);
    return parseJson(*source).value();
}

class DataFolder {
public:
    DataFolder() : path(executableDir().parent_path() / (L"palette-test-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64()))) {
        std::filesystem::create_directory(path);
        previous_.resize(32768);
        previous_.resize(GetEnvironmentVariableW(L"MULTITOOL_DATA_DIR", previous_.data(), static_cast<DWORD>(previous_.size())));
        SetEnvironmentVariableW(L"MULTITOOL_DATA_DIR", path.c_str());
    }
    ~DataFolder() {
        SetEnvironmentVariableW(L"MULTITOOL_DATA_DIR", previous_.empty() ? nullptr : previous_.c_str());
        std::error_code ignored;
        std::filesystem::remove_all(path, ignored);
    }
    const std::filesystem::path path;

private:
    std::wstring previous_;
};

Model model(ContextKind kind, std::vector<std::string> recent = {}, const std::function<void(Json&)>& adjust = {}) {
    Settings settings;
    settings.root = asset(L"settings.json");
    settings.root["language"] = "ru";
    if (adjust) adjust(settings.root);
    Model result(std::move(settings), asset(L"menus.json"), std::move(recent));
    result.context.kind = kind;
    if (kind == ContextKind::Text) result.context.text = "ghbdtn";
    if (kind == ContextKind::Files) result.context.files = {L"C:\\none\\a.png", L"C:\\none\\b.jpg"};
    return result;
}

const MenuNode* child(const MenuNode& root, std::string_view id) {
    const auto found = std::ranges::find(root.children, id, &MenuNode::id);
    return found == root.children.end() ? nullptr : &*found;
}

DWORD run(const std::vector<std::wstring>& arguments, DWORD timeout) {
    std::string error;
    auto process = launchProcess(executableDir() / L"mt-palette.exe", arguments, &error);
    MT_CHECK(process);
    if (WaitForSingleObject(process.get(), timeout) != WAIT_OBJECT_0) {
        TerminateProcess(process.get(), 99);
        WaitForSingleObject(process.get(), 1000);
    }
    DWORD code = 99;
    MT_CHECK(GetExitCodeProcess(process.get(), &code));
    return code;
}

}

MT_TEST(options_match_core_launch) {
    const auto options = parseOptions({L"--style", L"list", L"--trigger", L"hold", L"--x", L"-1200", L"--y", L"40",
        L"--window", L"65938", L"--prewarm"});
    MT_CHECK(options);
    MT_CHECK(options->style == MenuStyle::List && options->hold && options->prewarm && !options->tray);
    MT_CHECK(options->point && options->point->x == -1200 && options->point->y == 40);
    MT_EQ(reinterpret_cast<std::uintptr_t>(options->window), 65938U);
    MT_CHECK(parseOptions({L"--menu", L"tray"})->tray);
    MT_EQ(parseOptions({L"--action", L"text.layout"})->action, std::string("text.layout"));
    MT_CHECK(!parseOptions({}));
    MT_CHECK(!parseOptions({L"--style", L"cube"}));
    MT_CHECK(!parseOptions({L"--x", L"5"}));
    MT_CHECK(!parseOptions({L"--x", L"5a", L"--y", L"1"}));
    MT_CHECK(!parseOptions({L"--unknown", L"1"}));
    MT_CHECK(!parseOptions({L"--action"}));
}

MT_TEST(files_list_is_read_and_deleted) {
    const DataFolder folder;
    const auto file = folder.path / L"files.json";
    MT_CHECK(writeFileAtomic(file, "[\"C:\\\\\xD0\xA4\xD0\xBE\xD1\x82\xD0\xBE\\\\a.png\",\"b.png\"]"));
    const auto files = takeFiles(file);
    MT_CHECK(files && files->size() == 2);
    MT_CHECK(files->front() == L"C:\\Фото\\a.png");
    MT_CHECK(!std::filesystem::exists(file));
    MT_CHECK(writeFileAtomic(file, "{\"a\":1}"));
    MT_CHECK(!takeFiles(file));
    MT_CHECK(!std::filesystem::exists(file));
    MT_CHECK(!takeFiles(file));
}

MT_TEST(menus_follow_context) {
    auto files = model(ContextKind::Files);
    files.targets = {{"bmp", "png"}, {}, {}, "png"};
    const auto remembered = files.menu(false);
    MT_EQ(child(remembered, "file.convert")->children.front().id, std::string("file.convert.png"));
    files.targets = {{"bmp", "png"}, {"webp"}};
    const auto root = files.menu(false);
    const auto* convert = child(root, "file.convert");
    MT_CHECK(convert && convert->children.size() == 3);
    MT_CHECK(files.display(convert->children[0]).disabled.empty());
    MT_CHECK(!files.display(convert->children[2]).disabled.empty());
    const auto call = files.invocation(convert->children[1]);
    MT_EQ(call.action, std::string("file.convert"));
    MT_EQ(call.params["to"].asString(), std::string("png"));
    MT_EQ(call.params.asObject().size(), 1U);
    files.targets = {};
    const auto empty = files.menu(false);
    MT_CHECK(!files.display(*child(empty, "file.convert")).disabled.empty());

    const auto text = model(ContextKind::Text);
    MT_CHECK(child(text.menu(false), "text.layout"));
    MT_CHECK(!child(text.menu(false), "file.convert"));
    MT_CHECK(!text.contextLine().empty());

    const auto none = model(ContextKind::None);
    MT_CHECK(!none.display(*child(none.menu(false), "menu.recent")).disabled.empty());
    const auto used = model(ContextKind::None, {"text.upper", "missing.action"});
    MT_EQ(child(used.menu(false), "menu.recent")->children.size(), 1U);
}

MT_TEST(settings_stay_outside_every_menu) {
    for (const auto kind : {ContextKind::None, ContextKind::Text, ContextKind::Files}) {
        const auto source = model(kind);
        MT_CHECK(source.dock() && source.dock()->action == "app.settings");
        for (const bool tray : {false, true}) MT_CHECK(!child(source.menu(tray), "app.settings"));
    }
}

MT_TEST(menus_respect_disabled_actions) {
    const auto text = model(ContextKind::Text, {}, [](Json& root) { root["disabledActions"] = Json::Array{"text.layout"}; });
    const auto root = text.menu(false);
    MT_CHECK(!child(root, "text.layout"));
    for (const auto& node : text.searchIndex(root).nodes) MT_CHECK(node.action != "text.layout");
    for (const auto* info : text.textActions()) MT_CHECK(info->id != "text.layout");
    const auto recent = model(ContextKind::None, {"text.layout", "text.upper"}, [](Json& settings) {
        settings["disabledActions"] = Json::Array{"text.layout", "app.settings"};
        settings["menu"]["pinned"] = Json::Array{"text.layout"};
    });
    const auto none = recent.menu(false);
    MT_CHECK(!child(none, "app.settings"));
    MT_EQ(child(none, "menu.recent")->children.size(), 1U);
    MT_CHECK(child(none, "menu.pinned")->children.empty());
    auto files = model(ContextKind::Files, {}, [](Json& settings) { settings["disabledActions"] = Json::Array{"file.convert"}; });
    files.targets = {{"png"}, {}};
    MT_CHECK(!child(files.menu(false), "file.convert"));
    for (const auto& node : files.searchIndex(files.menu(false)).nodes) MT_CHECK(node.action != "file.convert");
}

MT_TEST(parameters_come_from_settings_then_node) {
    const auto text = model(ContextKind::Text, {}, [](Json& settings) {
        settings["actionParams"] = Json::Object{{"text.translit", Json::Object{{"mode", "links"}, {"other", nullptr}}},
            {"file.convert", Json::Object{{"quality", 80}, {"to", "bmp"}}}};
    });
    MenuNode node;
    node.action = "text.translit";
    MT_EQ(text.invocation(node).params["mode"].asString(), std::string("links"));
    MT_CHECK(!text.invocation(node).params.find("other"));
    node.params = Json::Object{{"mode", "gost"}, {"ui.title", "x"}};
    MT_EQ(text.invocation(node).params["mode"].asString(), std::string("gost"));
    MT_CHECK(!text.invocation(node).params.find("ui.title"));
    node.action = "file.convert";
    node.params = Json::Object{{"to", "png"}};
    const auto convert = text.invocation(node).params;
    MT_EQ(convert["to"].asString(), std::string("png"));
    MT_EQ(convert["quality"].asInt(), 80);
    MT_CHECK(text.parameters("text.upper").asObject().empty());
}

MT_TEST(menu_titles_may_be_literal) {
    const auto text = model(ContextKind::Text);
    MenuNode node;
    node.id = node.action = "text.upper";
    node.titleKey = "My capitals";
    MT_CHECK(text.display(node).title == L"My capitals");
    node.titleKey = "action.text.upper";
    MT_CHECK(text.display(node).title == label("action.text.upper"));
    MT_CHECK(text.display(node).title != L"action.text.upper");
    for (const auto missing : {"", "menu.text.upper"}) {
        node.titleKey = missing;
        MT_CHECK(text.display(node).title == label("action.text.upper"));
    }
}

MT_TEST(search_keeps_entries_with_own_parameters) {
    Settings settings;
    settings.root = asset(L"settings.json");
    settings.root["language"] = "ru";
    auto menus = asset(L"menus.json");
    const auto entry = [](const char* title, const char* mode) {
        return Json(Json::Object{{"id", title}, {"titleKey", title}, {"icon", "text.translit"}, {"action", "text.translit"},
            {"params", Json::Object{{"mode", mode}}}});
    };
    menus["text"]["children"] = Json::Array{entry("Zqx one", "gost"), entry("Zqx two", "links")};
    Model text(std::move(settings), std::move(menus), {});
    text.context = {ContextKind::Text, "a", {}, nullptr};
    const auto rows = text.search(L"zqx", text.searchIndex(text.menu(false)));
    MT_EQ(rows.size(), 2U);
}

MT_TEST(tray_menu_shows_state) {
    auto tray = model(ContextKind::None);
    tray.tray = true;
    MT_CHECK(child(tray.menu(true), "app.pause"));
    MT_CHECK(!tray.display(*child(tray.menu(true), "app.tasks")).disabled.empty());
    tray.status = {true, 2};
    MT_CHECK(child(tray.menu(true), "app.resume"));
    MT_CHECK(tray.display(*child(tray.menu(true), "app.tasks")).disabled.empty());
}

MT_TEST(search_and_answers) {
    const auto text = model(ContextKind::Text);
    const auto index = text.searchIndex(text.menu(false));
    MT_EQ(text.search(L"верхний", index).front().node.action, std::string("text.upper"));
    MT_EQ(text.search(L"upper", index).front().node.action, std::string("text.upper"));
    const auto web = text.search(L"щщщщ", index);
    MT_EQ(web.size(), 1U);
    MT_EQ(text.invocation(web.front().node).text.value_or(""), wideToUtf8(L"щщщщ").value());
    MT_CHECK(model(ContextKind::None).search(L"щщщщ", index).empty());
    MT_CHECK(text.answer(L"15% от 3400")->value == L"510");
    MT_CHECK(text.answer(L"=2+2")->value == L"4");
    MT_CHECK(text.answer(L"5/0")->error);
    MT_CHECK(!text.answer(L"верхний"));
    MT_CHECK(!text.answer(L"="));
}

MT_TEST(recent_actions) {
    std::vector<std::string> recent;
    for (int i = 0; i < 30; ++i) recent = remember(std::move(recent), "a" + std::to_string(i));
    MT_EQ(recent.size(), 24U);
    recent = remember(std::move(recent), "a10");
    MT_EQ(recent.front(), std::string("a10"));
    MT_EQ(recent.size(), 24U);
    const DataFolder folder;
    auto text = model(ContextKind::Text);
    MT_CHECK(text.record("text.upper").empty());
    MT_EQ(text.lastTextAction(), std::string("text.upper"));
    MT_EQ(parseJson(readFile(folder.path / L"recent.json").value())->asArray().front().asString(), std::string("text.upper"));
}

MT_TEST(targets_are_ranked_only_over_limit) {
    MT_CHECK(rankTargets({"avi", "mp4"}, 8) == std::vector<std::string>({"avi", "mp4"}));
    MT_EQ(rankTargets({"avi", "mov", "mp3", "mp4", "wav"}, 4).front(), std::string("mp4"));
}

MT_TEST(palette_texts_exist_in_both_languages) {
    for (const auto language : {"ru", "en"}) {
        const auto text = readFile(assetsDir() / L"i18n" / (L"palette." + utf8ToWide(language).value() + L".json"));
        const auto catalog = parseJson(text.value());
        MT_CHECK(catalog && catalog->isObject());
        for (const auto& [key, value] : catalog->asObject()) {
            MT_CHECK(tr(key, language) == value.asString());
            MT_CHECK(tr(key, "ru") != key && tr(key, "en") != key);
        }
    }
}

MT_TEST(extensions_blocked_unless_asked) {
    Settings settings;
    settings.root = Json::Object{};
    MT_CHECK(!extensionsAllowed(settings, false));
    MT_CHECK(extensionsAllowed(settings, true));
    settings.root["menu"]["compatibility"] = true;
    MT_CHECK(extensionsAllowed(settings, false));
    settings.root["menu"]["compatibility"] = false;
    MT_CHECK(!extensionsAllowed(settings, false));
}

MT_TEST(search_accepts_russian_and_english_keys) {
    MT_CHECK(blockExtensions());
    auto text = model(ContextKind::Text);
    Canvas canvas;
    MenuEvents events;
    events.run = [](MenuNode) {};
    events.type = [](wchar_t) {};
    events.copy = [](std::string) {};
    events.control = [](WPARAM, LPARAM) {};
    events.closed = [] {};
    PanelWindow panel(events, MenuStyle::List, false, false);
    panel.attach(canvas, text, text.settings.theme());
    panel.open(text.menu(false), {600, 400}, PanelWindow::Placement::Cursor);
    const auto edit = GetDlgItem(panel.handle(), 1);
    MT_CHECK(edit);
    HKL layouts[64]{};
    const int count = GetKeyboardLayoutList(64, layouts);
    const auto previous = GetKeyboardLayout(0);
    int tested = 0;
    for (const auto& [language, expected] : {std::pair{LANG_RUSSIAN, std::wstring_view(L"стр")}, {LANG_ENGLISH, std::wstring_view(L"cnh")}}) {
        const auto found = std::find_if(layouts, layouts + count, [&](HKL layout) {
            return PRIMARYLANGID(LOWORD(reinterpret_cast<std::uintptr_t>(layout))) == language;
        });
        if (found == layouts + count) continue;
        ActivateKeyboardLayout(*found, 0);
        SetWindowTextW(edit, L"");
        for (const UINT key : {'C', 'N', 'H'}) PostMessageW(edit, WM_KEYDOWN, key, 1 | (MapVirtualKeyW(key, MAPVK_VK_TO_VSC) << 16));
        MSG message{};
        for (int i = 0; i < 200 && PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE); ++i) {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
        const auto typed = windowText(edit);
        ActivateKeyboardLayout(previous, 0);
        MT_CHECK(typed == expected);
        ++tested;
    }
    MT_CHECK(tested > 0);
    std::cout << "keyboard layouts typed: " << tested << '\n';
}

MT_TEST(palette_rejects_bad_arguments) {
    MT_EQ(run({}, 4000), 2UL);
    MT_EQ(run({L"--style", L"cube"}, 4000), 2UL);
}

MT_TEST(prewarmed_palette_is_found_and_cancelled) {
    const DataFolder folder;
    auto process = launchProcess(executableDir() / L"mt-palette.exe",
        {L"--style", L"radial", L"--trigger", L"hold", L"--menu", L"tray", L"--x", L"0", L"--y", L"0", L"--prewarm"});
    MT_CHECK(process);
    struct Search { DWORD id; HWND window; } search{GetProcessId(process.get()), nullptr};
    for (int i = 0; i < 300 && !search.window; ++i) {
        EnumWindows([](HWND window, LPARAM data) -> BOOL {
            auto& state = *reinterpret_cast<Search*>(data);
            DWORD id = 0;
            wchar_t name[64]{};
            GetWindowThreadProcessId(window, &id);
            GetClassNameW(window, name, 64);
            if (id != state.id || std::wstring_view(name) != L"MultiTool.Palette") return TRUE;
            state.window = window;
            return FALSE;
        }, reinterpret_cast<LPARAM>(&search));
        Sleep(10);
    }
    const bool hidden = search.window && !IsWindowVisible(search.window);
    if (search.window) PostMessageW(search.window, RegisterWindowMessageW(L"MultiTool.Palette.Control"), 2, 0);
    const bool exited = WaitForSingleObject(process.get(), 4000) == WAIT_OBJECT_0;
    if (!exited) TerminateProcess(process.get(), 99);
    MT_CHECK(search.window);
    MT_CHECK(hidden);
    MT_CHECK(exited);
}

MT_TEST(review_release_before_corner_shift_does_not_run_action) {
    const auto source = model(ContextKind::Files);
    Canvas canvas;
    std::vector<std::string> ran;
    int closed = 0;
    MenuEvents events;
    events.run = [&](MenuNode node) { ran.push_back(node.action); };
    events.closed = [&] { ++closed; };
    events.control = [](WPARAM, LPARAM) {};
    const auto work = screenAt({0, 0}).work;
    const POINT presses[] = {{work.left + 40, (work.top + work.bottom) / 2}, {(work.left + work.right) / 2, work.top + 40},
        {work.right - 40, (work.top + work.bottom) / 2}};
    for (const auto press : presses) {
        RadialWindow window(events, true, false);
        window.attach(canvas, source, source.settings.theme());
        window.open(source.menu(false), press);
        window.release(press);
    }
    for (const auto& action : ran) std::cout << "ran without pointer movement: " << action << "\n";
    MT_CHECK(ran.empty());
}

MT_TEST(default_menus_show_complete_labels) {
    Canvas canvas;
    int incomplete = 0;
    for (const auto language : {"ru", "en"}) {
        const auto english = [&](Json& root) { root["language"] = language; };
        std::vector<std::pair<Model, bool>> menus;
        for (const auto kind : {ContextKind::None, ContextKind::Text, ContextKind::Files}) menus.emplace_back(model(kind, {}, english), false);
        menus.emplace_back(model(ContextKind::None, {}, english), true);
        menus[2].first.targets = {{"png", "jpg", "bmp", "tiff", "gif", "ico"}, {"webp"}, {}};
        for (const auto& [source, tray] : menus) {
            RadialState state(source.menu(tray), {}, false);
            const auto display = [&](const MenuNode& node) { return source.display(node); };
            const auto check = [&] {
                for (const auto& entry : radialLabels(canvas, state, display)) {
                    if (entry.shown && entry.complete) continue;
                    ++incomplete;
                    std::wstring title = display(*nodeAt(state.tree, entry.path)).title;
                    std::cout << language << " label cut: " << wideToUtf8(title).value_or("") << " width " << entry.box.right - entry.box.left
                        << (entry.shown ? "" : " dropped") << '\n';
                }
            };
            check();
            for (int i = 0; i < static_cast<int>(state.tree.children.size()); ++i) {
                if (state.tree.children[static_cast<std::size_t>(i)].children.empty()) continue;
                state.fan = {i};
                check();
            }
        }
    }
    MT_EQ(incomplete, 0);
}

MT_TEST(render_test_writes_images) {
    const DataFolder folder;
    const auto images = folder.path / L"images";
    MT_EQ(run({L"--render-test", images.native()}, 60000), 0UL);
    std::size_t count = 0;
    for (const auto& entry : std::filesystem::directory_iterator(images)) {
        std::ifstream file(entry.path(), std::ios::binary);
        char header[4]{};
        file.read(header, 4);
        MT_CHECK(std::string_view(header, 4) == "\x89PNG");
        ++count;
    }
    MT_CHECK(count >= 8 * 35);
    for (const auto name : {L"radial-fan-case-dark-150-ru.png", L"list-search-light-100-en.png", L"grid-text-dark-100-ru.png",
             L"result-input-light-150-ru.png", L"toast-copied-dark-100-en.png"}) {
        MT_CHECK(std::filesystem::exists(images / name));
    }
}

MT_TEST(ask_window_returns_text_and_closes_on_escape) {
    std::string accepted;
    int closed = 0;
    bool secret = false, ran = false;
    std::thread([&] {
        const auto desktop = CreateDesktopW(L"MultiToolAskTest", nullptr, nullptr, 0, GENERIC_ALL, nullptr);
        if (!desktop || !SetThreadDesktop(desktop)) return;
        {
            mt::Canvas canvas;
            const auto settings = mt::Settings{};
            AskWindow window(canvas, settings.theme(), {[&](std::string text) { accepted = std::move(text); }, [&] { ++closed; }});
            mt::AskView view;
            view.action.title = L"Страницы";
            view.action.icon = "pdf.extract";
            view.label = L"Какие страницы оставить";
            view.run = L"Выполнить";
            view.cancel = L"Отмена";
            window.open(view, true, {200, 200});
            const auto edit = GetDlgItem(window.handle(), 1);
            secret = (GetWindowLongPtrW(edit, GWL_STYLE) & ES_PASSWORD) != 0;
            SendMessageW(edit, WM_KEYDOWN, VK_RETURN, 0);
            const bool ignoredEmpty = accepted.empty();
            SetWindowTextW(edit, L"1-3, 7");
            SendMessageW(edit, WM_KEYDOWN, VK_RETURN, 0);
            SendMessageW(edit, WM_KEYDOWN, VK_ESCAPE, 0);
            SendMessageW(window.handle(), WM_COMMAND, MAKEWPARAM(13, BN_CLICKED), 0);
            ran = ignoredEmpty;
        }
        CloseDesktop(desktop);
    }).join();
    MT_CHECK(ran);
    MT_CHECK(secret);
    MT_EQ(accepted, "1-3, 7");
    MT_EQ(closed, 2);
}

MT_TEST(locked_archive_can_be_asked_for_a_password) {
    const std::vector<std::wstring> args{L"--ask", L"--action", L"archive.extract", L"--files-from", L"C:\\list.json"};
    const auto options = parseOptions(args);
    MT_CHECK(options && options->ask);
    mt::ActionRegistry actions;
    mt::registerTools(actions);
    for (const auto id : {"archive.extract", "archive.test"}) {
        const auto asked = requiredParameter(*actions.find(id));
        MT_CHECK(asked && asked->id == "password" && asked->secret);
        MT_CHECK(mt::tr("tool.ask." + std::string(id)) != "tool.ask." + std::string(id));
    }
}
