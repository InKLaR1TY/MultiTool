#include "actions.h"
#include "i18n.h"
#include "menu.h"
#include "paths.h"
#include "test.h"

using namespace mt;

namespace {

void verifyMenuNode(const MenuNode& node, const Json& icons) {
    MT_CHECK(!node.id.empty());
    for (const auto lang : {"ru", "en"}) {
        MT_CHECK(tr(node.titleKey, lang) != node.titleKey);
        if (!node.action.empty()) {
            const auto key = "action." + node.action;
            MT_CHECK(tr(key, lang) != key);
        }
    }
    for (const auto& child : node.children) {
        MT_EQ(child.icon, child.id);
        MT_CHECK(!icons[child.icon].asString().empty());
        if (child.id.starts_with("menu.")) {
            MT_CHECK(child.action.empty());
            MT_EQ(child.titleKey, child.id);
        } else {
            MT_EQ(child.action, child.id);
            MT_EQ(child.titleKey, "action." + child.id);
            MT_CHECK(child.children.empty());
        }
        verifyMenuNode(child, icons);
    }
}

void verifyOrder(const MenuNode& menu, std::initializer_list<std::string_view> expected) {
    MT_EQ(menu.children.size(), expected.size());
    std::size_t index = 0;
    for (const auto id : expected) MT_EQ(menu.children.at(index++).id, id);
}

}

MT_TEST(default_menus_and_translations) {
    const auto source = readFile(assetsDir() / L"defaults" / L"menus.json");
    MT_CHECK(source);
    const auto menus = parseJson(*source);
    MT_CHECK(menus);
    const auto iconsSource = readFile(assetsDir() / L"icons" / L"icons.json");
    MT_CHECK(iconsSource);
    MT_EQ(iconsSource, readFile(MT_UI_ICON_SOURCE));
    const auto icons = parseJson(*iconsSource);
    MT_CHECK(icons && icons->isObject());
    for (const auto id : {"none", "text", "files", "tray"}) {
        const auto menu = loadMenu(*menus, id);
        MT_EQ(menu.id, id);
        MT_CHECK(!menu.children.empty());
        verifyMenuNode(menu, *icons);
    }
    const auto none = loadMenu(*menus, ContextKind::None, L"");
    verifyOrder(none, {"palette.input", "palette.calc", "menu.screen", "clip.history", "menu.system", "menu.dev", "menu.helpers", "text.snippets", "menu.auto", "menu.user", "media.download", "menu.recent", "menu.pinned", "app.settings"});
    MT_EQ(none.children.at(11).dynamic, "recent");
    MT_EQ(none.children.at(12).dynamic, "pinned");

    const auto text = loadMenu(*menus, ContextKind::Text, L"");
    verifyOrder(text, {"text.layout", "menu.case", "menu.clean", "menu.lines", "menu.extract", "menu.misc", "menu.dev_text", "help.qr", "text.snippet_add", "menu.user", "media.download"});
    verifyOrder(text.children.at(1), {"text.upper", "text.lower", "text.title", "text.sentence", "text.invert",
        "text.camel", "text.snake", "text.kebab"});
    verifyOrder(text.children.at(2), {"text.trim", "text.join_lines", "text.typography", "text.plain_paste",
        "text.translit", "text.slug"});
    verifyOrder(text.children.at(3), {"text.sort", "text.unique", "text.reverse", "text.number", "text.count", "text.diff"});
    verifyOrder(text.children.at(4), {"text.extract_urls", "text.extract_emails", "text.extract_phones",
        "text.extract_numbers", "text.regex_test"});
    verifyOrder(text.children.at(5), {"text.number_words", "text.money_words", "text.lorem", "text.search_web"});

    const auto files = loadMenu(*menus, ContextKind::Files, L"explorer.exe");
    verifyOrder(files, {"file.convert", "menu.pdf", "menu.image", "menu.media", "menu.archive", "menu.file_tools", "file.copy_path", "file.copy_name", "file.hash", "file.open_terminal", "menu.user"});
    for (const auto* submenu : {&none.children.at(4), &none.children.at(5), &none.children.at(6), &files.children.at(5), &text.children.at(6)})
        MT_CHECK(submenu->children.size() <= 8);
    MT_CHECK(std::ranges::find(files.children.at(5).children, std::string("file.lockers"), &MenuNode::id) != files.children.at(5).children.end());
    MT_EQ(files.children.front().dynamic, "convert.targets");
    verifyOrder(loadMenu(*menus, "tray"), {"tray.actions", "menu.screen", "clip.history", "app.pause", "app.tasks", "app.settings", "app.quit"});
    MT_CHECK(!(*icons)["app.resume"].asString().empty());
    MT_CHECK(systemLanguage() == "ru" || systemLanguage() == "en");
    MT_EQ(uiLanguage("system"), systemLanguage());
    MT_EQ(uiLanguage("en"), "en");
    MT_CHECK(setLanguage("system"));
    MT_EQ(tr("menu.clean"), tr("menu.clean", systemLanguage()));
    MT_EQ(tr("menu.clean", "system"), tr("menu.clean"));
    MT_CHECK(setLanguage("en"));
    MT_EQ(tr("action.file.convert"), "Convert");
    MT_CHECK(!setLanguage("missing"));
    MT_EQ(tr("action.file.convert"), "Convert");
    MT_CHECK(setLanguage("ru"));
    MT_EQ(tr("action.file.convert"), "Конвертер");
    MT_EQ(tr("menu.clean", "ru"), "Чистка");
    MT_EQ(tr("menu.clean", "en"), "Clean up");
    MT_EQ(tr("action.app.resume", "ru"), "Продолжить");
    MT_EQ(tr("action.app.resume", "en"), "Resume");
    MT_EQ(tr("menu.no_jobs", "ru"), "Нет задач");
    MT_EQ(tr("menu.no_jobs", "en"), "No jobs");
}

MT_TEST(translation_catalogs_have_equal_keys) {
    const auto directory = assetsDir() / L"i18n";
    std::string error;
    const auto russian = loadCatalog(directory, "ru", &error);
    MT_CHECK(russian && error.empty());
    const auto english = loadCatalog(directory, "en", &error);
    MT_CHECK(english && error.empty());
    MT_EQ(russian->asObject().size(), english->asObject().size());
    for (const auto& [key, title] : russian->asObject()) MT_CHECK(english->find(key));
}

MT_TEST(menu_process_override_and_unknown_process_fallback) {
    const auto menus = parseJson(R"({
        "text":{"children":[{"id":"base","action":"text.upper"}]},
        "overrides":{"Code.exe":{"text":{"children":[{"id":"custom","titleKey":"title.custom","params":{"value":2}}]}}}
    })");
    MT_CHECK(menus);
    const auto preferred = loadMenu(*menus, ContextKind::Text, LR"(C:\Приложения\CODE.EXE)");
    MT_EQ(preferred.children.size(), 1U);
    MT_EQ(preferred.children.front().titleKey, "title.custom");
    MT_EQ(preferred.children.front().params["value"].asInt(), 2);
    const auto fallback = loadMenu(*menus, ContextKind::Text, L"notepad.exe");
    MT_EQ(fallback.children.front().titleKey, "menu.base");
}

MT_TEST(registry_filters_dispatches_and_fills_parameters) {
    ActionRegistry registry;
    ActionInfo image;
    image.id = "image.resize";
    image.accepts = ContextKind::Files;
    image.minItems = 2;
    image.fileTypes = {"image/*"};
    image.params.push_back({"width", "int", 1600, {}});
    registry.add(std::move(image), [](const ActionContext&, const Json& params) {
        return ActionResult{true, std::to_string(params["width"].asInt()), {}, {}};
    });
    const auto entry = registry.find("image.resize");
    MT_CHECK(entry);
    ActionInfo global;
    global.id = "global";
    registry.add(std::move(global), [](const ActionContext&, const Json&) {
        return ActionResult{true, "ok", {}, {}};
    });
    MT_EQ(registry.find("image.resize"), entry);
    ActionContext context;
    MT_EQ(registry.forContext(context).size(), 2U);
    context.kind = ContextKind::Files;
    context.files = {L"Два файла.PNG"};
    MT_EQ(registry.forContext(context).size(), 1U);
    MT_EQ(registry.run("image.resize", context, {}).errorKey, "error.action.context");
    context.files.push_back(L"другой.jpg");
    MT_EQ(registry.forContext(context).size(), 2U);
    MT_EQ(registry.run("image.resize", context, {}).text, "1600");
    MT_EQ(registry.run("image.resize", context, Json::Object{{"width", 240}}).text, "240");
    context.files.push_back(L"контекст.txt");
    MT_EQ(registry.forContext(context).size(), 1U);
    MT_EQ(registry.run("unknown", context, {}).errorKey, "error.action.unknown");
}
