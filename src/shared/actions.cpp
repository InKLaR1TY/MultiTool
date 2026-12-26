#include "actions.h"
#include "modules.h"
#include "strings.h"

#include <algorithm>
#include <filesystem>
#include <stdexcept>

namespace mt {
namespace {

std::string_view mediaGroup(std::string_view extension) {
    constexpr std::string_view images[] = {"png", "jpg", "jpeg", "bmp", "gif", "tiff", "tif", "webp", "ico", "svg", "avif", "heic"};
    constexpr std::string_view videos[] = {"mp4", "mov", "mkv", "webm", "avi", "wmv", "m4v", "mpeg"};
    constexpr std::string_view audio[] = {"mp3", "wav", "flac", "ogg", "m4a", "aac", "opus", "wma", "aiff"};
    if (std::ranges::find(images, extension) != std::end(images)) return "image";
    if (std::ranges::find(videos, extension) != std::end(videos)) return "video";
    if (std::ranges::find(audio, extension) != std::end(audio)) return "audio";
    return {};
}

bool matchesFile(const std::wstring& file, const std::vector<std::string>& types) {
    const auto ext = wideToUtf8(std::filesystem::path(file).extension().native()).value_or("");
    const auto extension = asciiLower(std::string_view(ext).substr(ext.empty() ? 0 : 1));
    return std::ranges::any_of(types, [&](const auto& type) {
        const auto lower = asciiLower(type);
        std::string_view match(lower);
        if (match == "*" || match == "*/*") return true;
        if (match.starts_with("*.")) match.remove_prefix(2);
        else if (match.starts_with('.')) match.remove_prefix(1);
        if (match == extension) return true;
        const auto slash = match.find('/');
        if (slash == std::string_view::npos || match.substr(0, slash) != mediaGroup(extension)) return false;
        const auto subtype = match.substr(slash + 1);
        if (subtype == "*" || subtype == extension) return true;
        return (subtype == "jpeg" && extension == "jpg") || (subtype == "tiff" && extension == "tif");
    });
}

bool accepts(const ActionInfo& info, const ActionContext& context) {
    if (info.accepts == ContextKind::None) return true;
    if (info.accepts != context.kind) return false;
    if (context.kind != ContextKind::Files) return true;
    if (info.minItems > 0 && context.files.size() < static_cast<std::size_t>(info.minItems)) return false;
    return info.fileTypes.empty() || std::ranges::all_of(context.files, [&](const auto& file) {
        return matchesFile(file, info.fileTypes);
    });
}

}

std::string actionGroup(const ActionInfo& info) {
    if (!info.group.empty()) return info.group;
    return info.id.substr(0, info.id.find('.'));
}

void ActionRegistry::add(ActionInfo info, ActionHandler handler) {
    if (info.id.empty() || !handler || info.ui.empty() || (info.batch != "each" && info.batch != "all"))
        throw std::invalid_argument("Invalid action registration");
    if (find(info.id)) throw std::invalid_argument("Duplicate action ID");
    if (!moduleInstalled(info.id)) return;
    entries_.push_back({std::move(info), std::move(handler)});
}

const ActionInfo* ActionRegistry::find(std::string_view id) const {
    for (const auto& entry : entries_) {
        if (entry.info.id == id) return &entry.info;
    }
    return nullptr;
}

std::vector<const ActionInfo*> ActionRegistry::all() const {
    std::vector<const ActionInfo*> actions;
    for (const auto& entry : entries_) actions.push_back(&entry.info);
    return actions;
}

std::vector<const ActionInfo*> ActionRegistry::forContext(const ActionContext& context) const {
    std::vector<const ActionInfo*> actions;
    for (const auto& entry : entries_) {
        if (context.kind == ContextKind::None || accepts(entry.info, context)) actions.push_back(&entry.info);
    }
    return actions;
}

ActionResult ActionRegistry::run(std::string_view id, const ActionContext& context, const Json& params) const {
    for (const auto& entry : entries_) {
        if (entry.info.id != id) continue;
        if (!accepts(entry.info, context)) return {false, {}, "error.action.context", {}};
        if (!params.isNull() && !params.isObject()) return {false, {}, "error.action.params", {}};
        if (context.stop.stop_requested()) return {false, {}, {}, {}, {}, {}, true};

        Json merged = params.isObject() ? params : Json::Object{};
        for (const auto& param : entry.info.params) {
            if (!merged.find(param.id)) merged[param.id] = param.defaultValue;
        }
        return entry.handler(context, merged);
    }
    return {false, {}, "error.action.unknown", {}};
}

}
