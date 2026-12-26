#include "store.h"

#include "platform/platform_internal.h"
#include "shared/paths.h"
#include "shared/strings.h"

#include <algorithm>
#include <set>
#include <tuple>

namespace mt::helpers {
namespace {

using namespace std::chrono_literals;

constexpr std::wstring_view snippetFile = L"snippets.json";
constexpr std::size_t nameLimit = 400, textLimit = 1024 * 1024, countLimit = 5000;
constexpr unsigned stepLimit = 4096;

std::string trimmed(const std::string& text) {
    auto wideText = wide(text);
    while (!wideText.empty() && iswspace(wideText.front())) wideText.erase(0, 1);
    while (!wideText.empty() && iswspace(wideText.back())) wideText.pop_back();
    std::ranges::replace_if(wideText, [](wchar_t c) { return c < 32; }, L' ');
    return narrow(wideText);
}

Json snippet(const Json& input) {
    auto name = trimmed(textField(input, "name", nameLimit));
    const auto group = input["group"].isNull() ? std::string{} : trimmed(textField(input, "group", nameLimit));
    const auto& text = textField(input, "text", textLimit);
    if (name.empty() || text.empty()) throw web::ToolError("tools.error.input");
    return Json::Object{{"name", std::move(name)}, {"group", group}, {"text", text}};
}

std::string mark(const Json& item) {
    return stamp(item["name"].asString() + '\0' + item["group"].asString() + '\0' + item["text"].asString());
}

void checkBase(const Json& known, const Json& input) {
    if (!input["base"].isString() || input["base"].asString() != mark(known)) throw web::ToolError("conflict");
}

Json answer(Store& store, const web::Call& call) {
    Json::Array items;
    for (const auto& item : store.items())
        items.push_back(Json::Object{{"id", item["id"]}, {"name", item["name"]}, {"group", item["group"]}, {"text", item["text"]}, {"base", mark(item)}});
    return Json::Object{{"snippets", std::move(items)}, {"damaged", store.damaged()}, {"insert", call.target && IsWindow(call.target)}};
}

Json list(const Json&, web::Call& call) {
    Store store(snippetFile, "snippets");
    auto result = answer(store, call);
    if (!store.damaged().empty()) {
        store.forgive();
        store.save();
    }
    return result;
}

Json save(const Json& input, web::Call& call) {
    auto item = snippet(input);
    Store store(snippetFile, "snippets");
    if (const auto id = input["id"].asString(); !id.empty()) {
        auto* known = store.find(id);
        if (!known) throw web::ToolError("gone");
        checkBase(*known, input);
        item["id"] = id;
        *known = std::move(item);
    } else {
        if (store.items().size() >= countLimit) throw web::ToolError("full");
        item["id"] = newId();
        store.items().push_back(std::move(item));
    }
    store.save();
    return answer(store, call);
}

Json remove(const Json& input, web::Call& call) {
    Store store(snippetFile, "snippets");
    const auto id = input["id"].asString();
    if (const auto* known = store.find(id)) checkBase(*known, input);
    std::erase_if(store.items(), [&](const Json& item) { return item["id"].asString() == id; });
    store.save();
    return answer(store, call);
}

Json importFile(const Json& input, web::Call& call) {
    std::string error;
    const auto bytes = readFile(chosenPath(input), &error);
    if (!bytes) throw web::ToolError("tools.error.io", error);
    const auto root = parseJson(bytes->starts_with("\xEF\xBB\xBF") ? std::string_view(*bytes).substr(3) : std::string_view(*bytes));
    if (!root) throw web::ToolError("format");
    const auto& items = root->isArray() ? *root : (*root)["snippets"];
    if (!items.isArray()) throw web::ToolError("format");
    Store store(snippetFile, "snippets");
    using Key = std::tuple<std::string, std::string, std::string>;
    const auto key = [](const Json& item) { return Key{item["name"].asString(), item["group"].asString(), item["text"].asString()}; };
    std::set<Key> known;
    for (const auto& item : store.items()) known.insert(key(item));
    std::int64_t added = 0, same = 0, wrong = 0;
    for (const auto& given : items.asArray()) {
        web::stopIfAsked(call);
        Json item;
        try { item = snippet(given); } catch (const web::ToolError&) { ++wrong; continue; }
        if (!known.insert(key(item)).second) { ++same; continue; }
        if (store.items().size() >= countLimit) throw web::ToolError("full");
        item["id"] = newId();
        store.items().push_back(std::move(item));
        ++added;
    }
    if (added) store.save();
    auto result = answer(store, call);
    result["added"] = added;
    result["same"] = same;
    result["wrong"] = wrong;
    return result;
}

Json exportFile(const Json& input, web::Call&) {
    Json::Array items;
    {
        Store store(snippetFile, "snippets");
        for (const auto& item : store.items()) items.push_back(Json::Object{{"name", item["name"]}, {"group", item["group"]}, {"text", item["text"]}});
    }
    writeFile(chosenPath(input), dumpJson(Json::Object{{"snippets", std::move(items)}}));
    return Json::Object{};
}

Json clipboard(const Json&, web::Call& call) {
    bool open = false;
    for (int attempt = 0; attempt < 20 && !(open = OpenClipboard(call.window) != FALSE); ++attempt) Sleep(25);
    if (!open) throw web::ToolError("clipboard");
    std::wstring text;
    if (const HANDLE data = GetClipboardData(CF_UNICODETEXT)) {
        if (const auto* chars = static_cast<const wchar_t*>(GlobalLock(data))) {
            const auto size = std::min<std::size_t>(GlobalSize(data) / sizeof(wchar_t), textLimit);
            text.assign(chars, wcsnlen(chars, size));
            GlobalUnlock(data);
        }
    }
    CloseClipboard();
    return Json::Object{{"text", narrow(text)}};
}

bool comeForward(HWND window) {
    SetForegroundWindow(window);
    for (int attempt = 0; attempt < 100; ++attempt) {
        if (GetForegroundWindow() == window && captureFocusTarget(window)) return true;
        Sleep(5);
    }
    return false;
}

Json insert(const Json& input, web::Call& call) {
    const auto text = windowsLines(textField(input, "text", textLimit * 4));
    const auto left = input["left"].asInt();
    if (text.empty() || left < 0 || left > stepLimit) throw web::ToolError("tools.error.input");
    const HWND target = call.target ? GetAncestor(call.target, GA_ROOT) : nullptr;
    if (!target || !IsWindow(target)) throw web::ToolError("window");
    const auto back = [&](std::string key) {
        if (call.window) SetForegroundWindow(call.window);
        throw web::ToolError(std::move(key));
    };
    if (IsIconic(target) || !comeForward(target)) back("window");
    ReplaceOptions options;
    options.expectedFocus = captureFocusTarget(target);
    options.insert = true;
    const auto focus = options.expectedFocus;
    const auto tag = options.inputTag;
    auto outcome = replaceSelection(target, [&](std::string) { return std::optional(text); }, std::move(options));
    if (outcome.ok && left && GetForegroundWindow() == target && captureFocusTarget(target) == focus)
        platform::injectChord(platform::Chord::Left, static_cast<unsigned>(left), tag);
    waitForCleanup(outcome);
    if (!outcome.ok) back(outcome.errorKey.empty() ? "window" : outcome.errorKey);
    if (call.window) PostMessageW(call.window, WM_CLOSE, 0, 0);
    return Json::Object{};
}

}

void addSnippets(web::Module& module) {
    auto& operations = module.operations;
    operations["text.snippets.list"] = operations["text.snippet_add.list"] = list;
    operations["text.snippets.save"] = operations["text.snippet_add.save"] = save;
    operations["text.snippets.remove"] = remove;
    operations["text.snippets.import"] = importFile;
    operations["text.snippets.export"] = exportFile;
    operations["text.snippets.clipboard"] = clipboard;
    operations["text.snippets.insert"] = insert;
}

}
