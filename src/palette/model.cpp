#include "model.h"

#include "automation/run.h"
#include "convert/formats.h"

#include "convert/convert.h"
#include "screen/actions.h"
#include "shared/i18n.h"
#include "shared/paths.h"
#include "shared/strings.h"
#include "text/text.h"
#include "tools/catalog/tools.h"

#include <algorithm>
#include <array>

namespace mt::palette {
namespace {

constexpr std::array<std::string_view, 7> imageFormats{"png", "jpg", "webp", "bmp", "tiff", "gif", "ico"};
constexpr std::array<std::string_view, 5> videoFormats{"mp4", "mov", "mkv", "webm", "avi"};
constexpr std::array<std::string_view, 5> audioFormats{"mp3", "wav", "flac", "ogg", "m4a"};
constexpr std::string_view settingsAction = "app.settings";
constexpr std::string_view disabledKey = "ui.disabled";
constexpr std::string_view titleKey = "ui.title";
constexpr std::string_view formatKey = "ui.format";

bool in(const auto& values, std::string_view value) {
    return std::ranges::find(values, value) != std::ranges::end(values);
}

std::string_view formatIcon(std::string_view format) {
    if (format == "gif") return "format.gif";
    if (in(videoFormats, format)) return "format.video";
    if (in(audioFormats, format)) return "format.audio";
    const auto* known = convert::findFormat(format);
    if (!known) return "format.image";
    switch (known->media) {
    case convert::Media::Document: return "format.document";
    case convert::Media::Table: return "format.table";
    case convert::Media::Data: return "format.data";
    case convert::Media::Subtitle: return "format.subtitle";
    case convert::Media::Model: return "format.model";
    case convert::Media::Font: return "format.font";
    case convert::Media::Archive: return "format.archive";
    default: return "format.image";
    }
}

std::string upper(std::string text) {
    for (auto& c : text) if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
    return text;
}

std::vector<std::string> loadRecent() {
    const auto source = readFile(dataDir() / L"recent.json");
    const auto data = source ? parseJson(*source) : std::nullopt;
    std::vector<std::string> result;
    if (data) for (const auto& entry : data->asArray()) if (!entry.asString().empty()) result.push_back(entry.asString());
    return result;
}

void disable(MenuNode& node, std::string_view reason) {
    if (!node.params.isObject()) node.params = Json::Object{};
    node.params[disabledKey] = tr(reason);
}

std::wstring titleOf(const MenuNode& node, std::string_view language = {}) {
    if (const auto& raw = node.params[titleKey].asString(); !raw.empty()) return wide(raw);
    const auto translate = [&](const std::string& key) { return language.empty() ? tr(key) : tr(key, language); };
    const auto title = translate(node.titleKey);
    if (title != node.titleKey || (!title.empty() && title != "menu." + node.id)) return wide(title);
    return wide(node.action.empty() ? node.id : translate("action." + node.action));
}

}

std::wstring wide(std::string_view text) { return utf8ToWide(text).value_or(L""); }
std::wstring label(std::string_view key) { return wide(tr(key)); }

std::wstring label(std::string_view key, std::wstring_view value) {
    auto text = label(key);
    if (const auto i = text.find(L"%1"); i != text.npos) text.replace(i, 2, value);
    return text;
}

std::wstring counted(std::string_view key, std::size_t count, bool russian) {
    const auto tens = count % 100, ones = count % 10;
    const auto form = russian ? (ones == 1 && tens != 11 ? ".one" : ones >= 2 && ones <= 4 && (tens < 12 || tens > 14) ? ".few" : ".many")
        : (count == 1 ? ".one" : ".many");
    return label(std::string(key) + form, std::to_wstring(count));
}

std::wstring hotkeyText(std::string_view hotkey) {
    if (hotkey.starts_with("Double") && hotkey.size() > 6) return wide(hotkey.substr(6)) + L" × 2";
    return wide(hotkey);
}

ConvertTargets findTargets(const std::vector<std::wstring>& files, const std::wstring& ffmpeg) {
    std::vector<std::wstring> sample, extensions;
    for (const auto& file : files) {
        auto extension = lowerText(std::filesystem::path(file).extension().native());
        if (std::ranges::find(extensions, extension) != extensions.end()) continue;
        extensions.push_back(std::move(extension));
        sample.push_back(file);
    }
    auto choices = targetChoices(sample);
    ConvertTargets result{std::move(choices.targets), {}, {}, std::move(choices.preferred)};
    if (!findFfmpeg(ffmpeg).empty()) return result;
    std::optional<std::vector<std::string>> possible;
    for (const auto& file : sample) {
        const auto format = detectFormat(file);
        std::vector<std::string> own;
        const auto add = [&](const auto& formats) {
            for (const auto value : formats) if (value != format) own.emplace_back(value);
        };
        if (in(imageFormats, format)) add(std::array<std::string_view, 1>{"webp"});
        if (in(videoFormats, format)) {
            add(videoFormats);
            own.emplace_back("gif");
        }
        if (in(videoFormats, format) || in(audioFormats, format)) add(audioFormats);
        if (!possible) possible = std::move(own);
        else std::erase_if(*possible, [&](const auto& value) { return !in(own, value); });
    }
    if (possible) for (auto& value : *possible) if (!in(result.available, value)) result.missingEngine.push_back(std::move(value));
    return result;
}

std::vector<std::string> rankTargets(std::vector<std::string> targets, std::size_t limit) {
    if (targets.size() <= limit) return targets;
    constexpr std::array<std::string_view, 7> useful{"mp4", "webm", "mp3", "gif", "mov", "mkv", "wav"};
    std::ranges::stable_sort(targets, {}, [&](const std::string& target) {
        return std::ranges::find(useful, target) - useful.begin();
    });
    return targets;
}

std::vector<std::string> remember(std::vector<std::string> recent, std::string_view action) {
    std::erase(recent, action);
    recent.insert(recent.begin(), std::string(action));
    if (recent.size() > 24) recent.resize(24);
    return recent;
}

Model::Model(Settings options) : Model(std::move(options), loadMenuFile().root, loadRecent()) {}

Model::Model(Settings options, Json menus, std::vector<std::string> recent)
    : settings(std::move(options)), menus_(std::move(menus)), recent_(std::move(recent)) {
    setLanguage(settings.root["language"].asString());
    registerTextActions(actions);
    registerFileActions(actions);
    registerScreenActions(actions);
    registerToolWindows(actions);
    registerUserActionsHere(actions, registerTextActions);
}

bool Model::russian() const { return uiLanguage(settings.root["language"].asString()) != "en"; }

bool Model::enabled(std::string_view action) const {
    return std::ranges::none_of(settings.root["disabledActions"].asArray(), [&](const Json& value) {
        return value.asString() == action;
    });
}

bool Model::accepted(std::string_view action) const {
    if (!enabled(action)) return false;
    const auto* info = actions.find(action);
    if (!info) return action.starts_with("app.") || action.starts_with("palette.") || action == "tray.actions";
    if (info->accepts == ContextKind::None || info->accepts == ContextKind::Text) {
        return shownKind() != ContextKind::Files || info->accepts == ContextKind::None;
    }
    if (contextPending) return shownKind() == ContextKind::Files;
    const auto fitting = actions.forContext(context);
    return context.kind == ContextKind::Files && std::ranges::find(fitting, info) != fitting.end();
}

ContextKind Model::shownKind() const {
    return contextPending && equalsIgnoreCase(process, L"explorer.exe") ? ContextKind::Files : context.kind;
}

MenuNode Model::actionNode(std::string_view action) const {
    MenuNode node;
    node.id = node.action = node.icon = action;
    if (const auto* info = isUserAction(action) ? actions.find(action) : nullptr) node.icon = info->icon;
    node.titleKey = "action." + node.id;
    if (action == "file.convert") node.dynamic = "convert.targets";
    return node;
}

std::vector<MenuNode> Model::actionNodes(const std::vector<std::string>& ids) const {
    std::vector<MenuNode> nodes;
    for (const auto& id : ids) {
        if (nodes.size() == 8) break;
        if (auto node = prepare(actionNode(id))) nodes.push_back(std::move(*node));
    }
    return nodes;
}

std::optional<MenuNode> Model::prepare(MenuNode node) const {
    if (!node.action.empty() && !accepted(node.action)) return std::nullopt;
    if (node.dynamic == "convert.targets") {
        node.children.clear();
        auto formats = targets.available;
        formats.insert(formats.end(), targets.missingEngine.begin(), targets.missingEngine.end());
        const auto limit = static_cast<std::size_t>(std::clamp<std::int64_t>(settings.root["menu"]["maxPerRing"].asInt(8), 4, 8));
        auto ranked = rankTargets(std::move(formats), limit);
        if (const auto last = std::ranges::find(ranked, targets.preferred); last != ranked.end())
            std::rotate(ranked.begin(), last, last + 1);
        for (const auto& format : ranked) {
            MenuNode child;
            child.id = "file.convert." + format;
            child.action = "file.convert";
            child.icon = formatIcon(format);
            child.params = Json::Object{{"to", format}, {std::string(titleKey), upper(format)}, {std::string(formatKey), true}};
            if (in(targets.missingEngine, format)) disable(child, "palette.disabled.ffmpeg");
            node.children.push_back(std::move(child));
        }
        if (node.children.empty()) {
            disable(node, contextPending || targetsPending ? "palette.loading.targets" : "palette.disabled.targets");
        }
        return node;
    }
    if (node.dynamic == "recent" || node.dynamic == "pinned") {
        std::vector<std::string> ids = recent_;
        if (node.dynamic == "pinned") {
            ids.clear();
            for (const auto& value : settings.root["menu"]["pinned"].asArray()) ids.push_back(value.asString());
        }
        node.children = actionNodes(ids);
        if (node.children.empty()) disable(node, node.dynamic == "recent" ? "palette.disabled.recent" : "palette.disabled.pinned");
        return node;
    }
    if (node.dynamic == "user") {
        node.children.clear();
        for (const auto* info : actions.all()) {
            if (!isUserAction(info->id)) continue;
            if (shownKind() != ContextKind::None && info->accepts != shownKind()) continue;
            if (auto child = prepare(actionNode(info->id))) node.children.push_back(std::move(*child));
        }
        return node.children.empty() ? std::nullopt : std::optional(std::move(node));
    }
    if (node.action == "app.pause" && status.paused) {
        node.id = node.action = node.icon = "app.resume";
        node.titleKey = "action.app.resume";
    }
    if (node.action == "app.tasks" && status.jobs == 0) disable(node, statusPending ? "palette.loading.status" : "menu.no_jobs");
    if (const auto* info = actions.find(node.action); info && node.children.empty()) {
        for (const auto& id : info->engines) if (in(targets.absentModules, id)) disable(node, "palette.disabled." + id);
    }
    if (node.children.empty()) return node.action.empty() ? std::nullopt : std::optional(std::move(node));
    std::vector<MenuNode> children;
    for (auto& child : node.children) if (auto ready = prepare(std::move(child))) children.push_back(std::move(*ready));
    node.children = std::move(children);
    if (node.children.empty()) return std::nullopt;
    return node;
}

MenuNode Model::menu(bool trayMenu) const {
    auto root = trayMenu ? loadMenu(menus_, "tray") : loadMenu(menus_, shownKind(), process);
    std::vector<MenuNode> children;
    for (auto& child : root.children) if (auto ready = prepare(std::move(child))) children.push_back(std::move(*ready));
    std::erase_if(children, [](const MenuNode& child) { return child.action == settingsAction; });
    root.children = std::move(children);
    root.action.clear();
    return root;
}

std::optional<MenuNode> Model::dock() const { return prepare(actionNode(settingsAction)); }

DisplayItem Model::display(const MenuNode& node) const {
    DisplayItem item;
    item.title = titleOf(node);
    item.icon = node.icon;
    item.disabled = wide(node.params[disabledKey].asString());
    item.submenu = !node.children.empty() && item.disabled.empty();
    item.network = node.action == "text.search_web";
    item.format = node.params[formatKey].asBool();
    item.danger = node.action == "app.quit";
    if (!node.action.empty() && !item.format) item.hotkey = hotkeyText(settings.root["hotkeys"][node.action].asString());
    return item;
}

Json Model::parameters(std::string_view action) const {
    Json result = Json::Object{};
    if (const auto* info = actions.find(action)) {
        if (std::ranges::find(info->params, "language", &ActionParam::id) != info->params.end()) {
            result["language"] = russian() ? "ru" : "en";
        }
    }
    for (const auto& [key, value] : settings.root["actionParams"][action].asObject()) {
        if (!value.isNull()) result[key] = value;
    }
    return result;
}

Invocation Model::invocation(const MenuNode& node) const {
    Invocation result{node.action, parameters(node.action), std::nullopt};
    for (const auto& [key, value] : node.params.asObject()) {
        if (key == "ui.text") result.text = value.asString();
        else if (!key.starts_with("ui.")) result.params[key] = value;
    }
    return result;
}

std::wstring Model::location(const MenuNode& root, const MenuPath& path, bool trailing) const {
    std::wstring result = tray ? label("palette.context.tray") : shownKind() == ContextKind::Text ? label("palette.context.text") :
        shownKind() == ContextKind::Files ? label("palette.context.files") : label("palette.context.root");
    MenuPath current;
    for (const auto index : path) {
        current.push_back(index);
        if (const auto* node = nodeAt(root, current)) result += L" › " + titleOf(*node);
    }
    return trailing ? result + L" › " : result;
}

std::wstring Model::contextProblem() const {
    if (contextPending || contextError.empty()) return {};
    return label(contextError == "error.platform.no_path" ? "palette.context.no_path" : contextError);
}

std::wstring Model::contextLine() const {
    if (tray) return label("palette.context.tray");
    if (contextPending) return label("palette.loading.context");
    if (auto problem = contextProblem(); !problem.empty()) return problem;
    if (context.kind == ContextKind::Text) {
        const auto text = wide(context.text);
        const auto characters = std::ranges::count_if(text, [](wchar_t c) { return c < 0xDC00 || c > 0xDFFF; });
        return label("palette.context.text") + L" · " + counted("palette.characters", static_cast<std::size_t>(characters), russian());
    }
    if (context.kind != ContextKind::Files) return label(unanswered ? "palette.context.unanswered" : "palette.context.none");
    std::vector<std::string> kinds;
    for (const auto& file : context.files) {
        auto kind = upper(wideToUtf8(std::filesystem::path(file).extension().native()).value_or(""));
        if (kind.size() < 2 || in(kinds, std::string_view(kind).substr(1))) continue;
        kinds.push_back(kind.substr(1));
    }
    auto result = counted("palette.files", context.files.size(), russian());
    for (std::size_t i = 0; i < std::min<std::size_t>(kinds.size(), 4); ++i) result += (i ? L", " : L" · ") + wide(kinds[i]);
    if (kinds.size() > 4) result += L"…";
    return result;
}

SearchIndex Model::searchIndex(const MenuNode& root) const {
    SearchIndex index;
    const auto recency = [&](std::string_view action) {
        const auto found = std::ranges::find(recent_, action);
        return found == recent_.end() ? 0 : static_cast<int>(recent_.end() - found);
    };
    const auto known = [&](const MenuNode& node, bool placed) {
        return std::ranges::any_of(index.nodes, [&](const MenuNode& other) {
            return other.action == node.action && (!placed || other.params == node.params) &&
                other.children.empty() == node.children.empty();
        });
    };
    const auto add = [&](const MenuNode& node, std::wstring location, MenuPath path = {}) {
        if (!node.action.empty() && known(node, !path.empty())) return;
        SearchEntry entry;
        entry.title = titleOf(node);
        entry.alternate = titleOf(node, russian() ? "en" : "ru");
        entry.secondary = std::move(location);
        entry.path = std::move(path);
        entry.recent = recency(node.action);
        if (const auto* info = actions.find(node.action); info && !node.params[formatKey].asBool()) {
            for (const auto& keyword : info->keywords) entry.keywords.push_back(wide(keyword));
        }
        index.nodes.push_back(node);
        index.entries.push_back(std::move(entry));
    };
    const auto walk = [&](const auto& self, const MenuNode& node, MenuPath path) -> void {
        for (std::size_t i = 0; i < node.children.size(); ++i) {
            const auto& child = node.children[i];
            if (child.dynamic == "recent" || child.dynamic == "pinned") continue;
            auto next = path;
            next.push_back(static_cast<int>(i));
            add(child, path.empty() ? std::wstring{} : location(root, path, false), next);
            self(self, child, std::move(next));
        }
    };
    walk(walk, root, {});
    for (const auto* info : actions.forContext(context)) {
        if (auto node = prepare(actionNode(info->id))) add(*node, {});
    }
    if (const auto node = dock()) add(*node, {});
    return index;
}

std::vector<SearchRow> Model::search(std::wstring_view query, const SearchIndex& index) const {
    std::vector<SearchRow> rows;
    if (const auto first = query.find_first_not_of(L' '); first != query.npos && query[first] == L'=') return rows;
    for (auto& match : searchActions(query, index.entries)) {
        rows.push_back({index.nodes[match.index], index.entries[match.index].secondary, std::move(match.emphasis),
            index.entries[match.index].path});
    }
    if (rows.empty() && context.kind == ContextKind::Text && enabled("text.search_web")) {
        auto node = actionNode("text.search_web");
        node.params = Json::Object{{"ui.text", wideToUtf8(query).value_or("")},
            {std::string(titleKey), wideToUtf8(label("palette.search_web", query)).value_or("")}};
        rows.push_back({std::move(node), {}, {}, {}});
    }
    return rows;
}

std::optional<QuickDisplay> Model::answer(std::wstring_view query) const {
    const auto first = query.find_first_not_of(L" =");
    if (first == query.npos) return std::nullopt;
    const auto result = quickAnswer(wideToUtf8(query.substr(first)).value_or(""));
    if (!result) return std::nullopt;
    QuickDisplay display;
    display.expression = wide(result->expression);
    if (!result->errorKey.empty()) {
        display.value = label(result->errorKey);
        display.error = true;
        return display;
    }
    if (result->value.empty()) return std::nullopt;
    auto value = result->value;
    if (russian()) std::ranges::replace(value, '.', ',');
    display.value = wide(value);
    if (!result->unitKey.empty()) {
        value += " " + tr(result->unitKey);
        display.value = wide(value);
    }
    display.copy = value;
    display.hint = label("palette.answer.copy");
    return display;
}

std::vector<const ActionInfo*> Model::textActions() const {
    std::vector<const ActionInfo*> result;
    for (const auto* info : actions.forContext({})) {
        if (info->accepts == ContextKind::Text && info->host != "tools" && info->id != "text.plain_paste" && enabled(info->id)) result.push_back(info);
    }
    return result;
}

std::string Model::lastTextAction() const {
    const auto available = textActions();
    for (const auto& id : recent_) {
        if (std::ranges::find(available, id, &ActionInfo::id) != available.end()) return id;
    }
    return available.empty() ? std::string{} : available.front()->id;
}

std::string Model::record(std::string_view action) {
    recent_ = remember(std::move(recent_), action);
    Json::Array values;
    for (const auto& value : recent_) values.emplace_back(value);
    std::string error;
    if (writeFileAtomic(dataDir() / L"recent.json", dumpJson(values), &error)) return {};
    return error.empty() ? "file.write" : error;
}

}
