#include "shared/i18n.h"
#include "shared/modules.h"
#include "shared/paths.h"
#include "shared/strings.h"
#include "shared/tool_launch.h"
#include "test.h"
#include "tools/catalog/tools.h"

#include <algorithm>
#include <set>

using namespace mt;

namespace {

ActionRegistry registry() {
    ActionRegistry result;
    registerToolWindows(result);
    return result;
}

const ModuleItem* itemFor(const ModuleCatalog& catalog, std::string_view id, const ModuleGroup** owner = nullptr) {
    for (const auto& group : catalog.groups) for (const auto& item : group.items) if (item.id == id) {
        if (owner) *owner = &group;
        return &item;
    }
    return nullptr;
}

}

MT_TEST(every_tool_window_is_registered_once) {
    const auto actions = registry();
    MT_EQ(actions.all().size(), toolWindows().size());
    std::set<std::string_view> ids;
    for (const auto& tool : toolWindows()) {
        MT_CHECK(ids.insert(tool.id).second && isToolAction(tool.id));
        const auto* info = actions.find(tool.id);
        MT_CHECK(info);
        MT_EQ(info->host, "tools");
        MT_EQ(info->ui, tool.window ? "window" : "none");
        MT_CHECK(info->accepts == (tool.anywhere ? ContextKind::None : tool.context));
        MT_CHECK(info->keywords.size() > 1);
        MT_CHECK(std::ranges::any_of(info->keywords, [](const auto& word) { return static_cast<unsigned char>(word.front()) > 127; }) || tool.id == "dev.xml");
    }
}

MT_TEST(every_tool_window_has_a_module_title_and_icon) {
    const auto catalog = loadModules(assetsDir());
    const auto icons = parseJson(readFile(assetsDir() / L"icons" / L"icons.json").value());
    MT_CHECK(catalog && icons);
    for (const auto& tool : toolWindows()) {
        const ModuleGroup* group = nullptr;
        const auto* item = itemFor(*catalog, tool.id, &group);
        MT_CHECK(item);
        auto files = item->files;
        files.insert(files.end(), group->files.begin(), group->files.end());
        const auto has = [&](const std::string& name) { return std::ranges::find(files, name) != files.end(); };
        MT_CHECK(has("mt-tools.exe") && has("tools-ui/index.html"));
        MT_CHECK(has("modules/" + wideToUtf8(toolLibrary(tool.id)).value()));
        MT_EQ(has("tools-ui/tool/" + std::string(tool.id) + ".js"), tool.window);
        const auto key = "action." + std::string(tool.id);
        for (const auto language : {"ru", "en"}) MT_CHECK(tr(key, language) != key);
        MT_CHECK(!(*icons)[tool.id].asString().empty());
    }
}

MT_TEST(tool_arguments_carry_the_window_and_the_mode) {
    const auto* rename = findToolWindow("file.rename");
    const auto* topmost = findToolWindow("window.topmost");
    MT_CHECK(rename && topmost && !findToolWindow("file.hash") && !findToolWindow("file") && !isToolAction("file.hash") && isToolAction("clip.next"));
    MT_CHECK(toolWindowArguments(*rename, nullptr) == std::vector<std::wstring>({L"--tool", L"file.rename"}));
    MT_CHECK(toolWindowArguments(*topmost, reinterpret_cast<HWND>(77)) == std::vector<std::wstring>({L"--run", L"window.topmost", L"--window", L"77"}));
}

MT_TEST(tool_receives_only_its_own_kind_of_context) {
    ActionContext files;
    files.kind = ContextKind::Files;
    files.files = {L"C:\\a.txt"};
    ActionContext text;
    text.kind = ContextKind::Text;
    text.text = "слово";
    MT_EQ(toolTarget("file.rename", files, nullptr).files.size(), 1u);
    MT_EQ(toolTarget("file.disk", files, nullptr).files.size(), 1u);
    MT_CHECK(toolTarget("dev.json", files, nullptr).files.empty());
    MT_EQ(toolTarget("dev.json", text, nullptr).text, "слово");
    MT_CHECK(toolTarget("help.calc", text, nullptr).text.empty());
}

MT_TEST(tool_job_is_written_only_when_there_is_something_to_pass) {
    MT_CHECK(toolJob({}, Json()).isNull());
    MT_CHECK(toolJob({}, Json::Object{}).isNull());
    const auto job = toolJob({{L"C:\\Папка\\a.txt"}, "", nullptr}, Json());
    MT_EQ(job["files"].asArray().at(0).asString(), "C:\\Папка\\a.txt");
    MT_CHECK(job["params"].isObject());
    MT_EQ(toolJob({}, Json::Object{{"mode", "x"}})["params"]["mode"].asString(), "x");
}
