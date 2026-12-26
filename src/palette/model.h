#pragma once

#include "ui/render.h"
#include "ui/search.h"

#include "shared/actions.h"
#include "shared/settings.h"

namespace mt::palette {

struct CoreStatus {
    bool paused = false;
    std::int64_t jobs = 0;
};

struct ConvertTargets {
    std::vector<std::string> available, missingEngine, absentModules;
    std::string preferred;
};

struct SearchRow {
    MenuNode node;
    std::wstring location;
    std::vector<unsigned> emphasis;
    MenuPath path;
};

struct SearchIndex {
    std::vector<MenuNode> nodes;
    std::vector<SearchEntry> entries;
};

struct Invocation {
    std::string action;
    Json params;
    std::optional<std::string> text;
};

std::wstring wide(std::string_view text);
std::wstring label(std::string_view key);
std::wstring label(std::string_view key, std::wstring_view value);
std::wstring counted(std::string_view key, std::size_t count, bool russian);
std::wstring hotkeyText(std::string_view hotkey);
ConvertTargets findTargets(const std::vector<std::wstring>& files, const std::wstring& ffmpeg);
std::vector<std::string> rankTargets(std::vector<std::string> targets, std::size_t limit);
std::vector<std::string> remember(std::vector<std::string> recent, std::string_view action);

class Model {
public:
    explicit Model(Settings settings);
    Model(Settings settings, Json menus, std::vector<std::string> recent);

    MenuNode menu(bool tray) const;
    std::optional<MenuNode> dock() const;
    DisplayItem display(const MenuNode& node) const;
    Invocation invocation(const MenuNode& node) const;
    Json parameters(std::string_view action) const;
    SearchIndex searchIndex(const MenuNode& root) const;
    std::vector<SearchRow> search(std::wstring_view query, const SearchIndex& index) const;
    std::optional<QuickDisplay> answer(std::wstring_view query) const;
    std::wstring contextLine() const;
    std::wstring contextProblem() const;
    std::wstring location(const MenuNode& root, const MenuPath& path, bool trailing) const;
    std::vector<const ActionInfo*> textActions() const;
    std::string lastTextAction() const;
    bool enabled(std::string_view action) const;
    bool russian() const;
    bool loading() const { return contextPending || statusPending; }
    std::string record(std::string_view action);

    Settings settings;
    ActionRegistry actions;
    ActionContext context;
    ConvertTargets targets;
    CoreStatus status;
    std::wstring process;
    bool tray = false;
    bool contextPending = false, targetsPending = false, statusPending = false, unanswered = false;
    std::string contextError;

private:
    std::optional<MenuNode> prepare(MenuNode node) const;
    MenuNode actionNode(std::string_view action) const;
    bool accepted(std::string_view action) const;
    ContextKind shownKind() const;
    std::vector<MenuNode> actionNodes(const std::vector<std::string>& ids) const;

    Json menus_;
    std::vector<std::string> recent_;
};

}
