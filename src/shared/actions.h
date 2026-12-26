#pragma once

#include "json.h"

#include <windows.h>

#include <filesystem>
#include <functional>
#include <list>
#include <optional>
#include <stop_token>

namespace mt {

enum class ContextKind { None, Text, Files };

struct ActionProgress {
    std::optional<double> fraction, secondsRemaining;
    std::string stageKey;
    bool operator==(const ActionProgress&) const = default;
};

struct ActionContext {
    ContextKind kind = ContextKind::None;
    std::string text;
    std::vector<std::wstring> files;
    HWND window = nullptr;
    std::stop_token stop;
    std::function<void(const ActionProgress&)> progress;
    std::filesystem::path outputDirectory;
};

struct ActionParam {
    std::string id, type;
    Json defaultValue;
    Json choices;
    std::optional<double> min, max, step;
    std::string unit;
    bool required = false;
    bool secret = false;
    std::string visibleWhen;
};

struct ActionInfo {
    std::string id;
    std::vector<std::string> keywords;
    ContextKind accepts = ContextKind::None;
    std::vector<std::string> fileTypes;
    int minItems = 0;
    std::vector<ActionParam> params;
    std::string host;
    std::string result;
    std::string icon;
    std::string group;
    std::vector<std::string> engines;
    std::string ui = "none";
    std::string batch = "each";
};

struct Notice {
    std::string key, detail;
    bool operator==(const Notice&) const = default;
};

struct ActionResult {
    bool ok = false;
    std::string text;
    std::string errorKey;
    std::string errorDetail;
    std::vector<std::filesystem::path> outputs;
    std::vector<Notice> notices;
    bool cancelled = false;
};

using ActionHandler = std::function<ActionResult(const ActionContext&, const Json& params)>;

std::string actionGroup(const ActionInfo& info);

class ActionRegistry {
public:
    void add(ActionInfo, ActionHandler);
    const ActionInfo* find(std::string_view id) const;
    std::vector<const ActionInfo*> all() const;
    std::vector<const ActionInfo*> forContext(const ActionContext&) const;
    ActionResult run(std::string_view id, const ActionContext&, const Json&) const;

private:
    struct Entry {
        ActionInfo info;
        ActionHandler handler;
    };
    std::list<Entry> entries_;
};

}
