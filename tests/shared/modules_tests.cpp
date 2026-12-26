#include "actions.h"
#include "modules.h"
#include "paths.h"
#include "test.h"

using namespace mt;

namespace {

ModuleCatalog sample() {
    return *readModules(*parseJson(R"({"groups":[
        {"id":"convert","items":[{"id":"convert.a","actions":["convert.a","file.convert"]},{"id":"convert.b","actions":["convert.b","file.convert"]}]},
        {"id":"screen","files":["mt-screen.exe"],"items":["screen.region","screen.scroll"]}]})"));
}

}

MT_TEST(shipped_module_list_is_valid) {
    const auto catalog = loadModules(assetsDir());
    MT_CHECK(catalog);
    MT_CHECK(allModules(*catalog).size() > 80);
}

MT_TEST(shared_action_disappears_only_with_its_last_module) {
    const auto catalog = sample();
    const auto absent = [&](ModuleSelection installed) { return moduleStateJson(catalog, installed)["absent"].asArray().size(); };
    MT_EQ(absent({"convert.a", "convert.b", "screen.region", "screen.scroll"}), 0u);
    MT_EQ(absent({"convert.a", "screen.region", "screen.scroll"}), 1u);
    MT_EQ(absent({"screen.region"}), 4u);
}

MT_TEST(update_keeps_the_choice_and_fills_complete_groups) {
    const auto catalog = sample();
    MT_CHECK(upgradedSelection(catalog, {{"convert.a"}, {"convert.a", "screen.region"}}) == ModuleSelection{"convert.a", "convert.b"});
    MT_CHECK(upgradedSelection(catalog, {{"convert.a"}, {"convert.a"}}) == allModules(catalog));
    MT_CHECK(upgradedSelection(catalog, {{}, {"convert.a", "convert.b", "screen.region", "screen.scroll"}}).empty());
}

MT_TEST(absent_function_is_not_registered) {
    useAbsentModules({"screen.scroll"});
    ActionRegistry registry;
    const auto nothing = [](const ActionContext&, const Json&) { return ActionResult{}; };
    for (const auto* id : {"screen.region", "screen.scroll"}) {
        ActionInfo info;
        info.id = id;
        registry.add(info, nothing);
    }
    useAbsentModules({});
    MT_EQ(registry.all().size(), 1u);
}

MT_TEST(media_goes_to_the_common_folder) {
    MT_EQ(mediaDir(false).parent_path(), homeDir());
    MT_CHECK(mediaDir(true) != mediaDir(false));
}
