#pragma once

#include "settings.h"

namespace mt::studio {

inline constexpr std::size_t messageLimit = documentLimit;

struct Request {
    int id;
    std::string method;
    Json payload;
};

std::optional<Request> decode(std::string_view message);
std::optional<int> messageId(std::string_view message);
bool validSettings(const Json& value);
bool validMenus(const Json& value);
bool usableMenus(const Json& value);
bool repairSettings(Json& settings);
Json knownMenus(const Json& value);
void replaceMenus(Json& target, const Json& menus);
void mergeSettings(Json& target, const Json& patch);
std::optional<Json> refusal(std::string_view message);

struct Bundle {
    Json settings, menus;
    Json::Array dropped;
};

Json makeBundle(const Json& settings, const Json& menus);
std::optional<Bundle> readBundle(const Json& data, const Json& current, const Json& defaults);
std::optional<std::pair<UINT, UINT>> parseHotkey(std::string_view value);

}
