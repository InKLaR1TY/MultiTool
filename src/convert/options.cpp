#include "convert.h"
#include "shared/paths.h"
#include "shared/strings.h"

namespace mt {
namespace {

constexpr std::string_view adjacent = "adjacent";

std::filesystem::path rememberedFile() {
    return localDataDir() / L"converter-formats.json";
}

Json rememberedTargets() {
    const auto text = readFile(rememberedFile());
    auto stored = text ? parseJson(*text) : std::nullopt;
    return stored && stored->isObject() ? std::move(*stored) : Json(Json::Object{});
}

}

ConvertOptions convertOptions(const Json& settings, const Json& params) {
    const auto& saved = settings["actionParams"]["file.convert"];
    const auto& general = settings["converter"];
    const auto choose = [&](std::string_view key) -> const std::string& {
        for (const auto* source : {&params, &saved, &general})
            if (const auto& value = (*source)[key]; value.isString() && !value.asString().empty()) return value.asString();
        return general[key].asString();
    };
    ConvertOptions options;
    options.target = asciiLower(choose("to"));
    options.rememberFormat = !general["rememberFormat"].isBool() || general["rememberFormat"].asBool();
    const auto& destination = choose("destination");
    const bool ownFolder = params["destination"].asString().empty() && !params["folder"].asString().empty();
    if (ownFolder || (!destination.empty() && destination != adjacent))
        options.folder = std::filesystem::path(utf8ToWide(choose("folder")).value_or(L""));
    return options;
}

std::string rememberedTarget(std::string_view from) {
    return rememberedTargets()[from].asString();
}

bool rememberTarget(std::string_view from, std::string_view target) {
    auto stored = rememberedTargets();
    if (stored[from].asString() == target) return true;
    stored[from] = target;
    return writeFileAtomic(rememberedFile(), dumpJson(stored));
}

}
