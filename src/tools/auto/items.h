#pragma once

#include "automation/run.h"
#include "web/module.h"

#include <functional>
#include <string>

namespace mt::automation {

struct ItemKind {
    std::string page, list;
    std::function<void(const Json& item)> check;
    std::string (*newId)() = newUserId;
};

Json itemsOf(std::string_view list);
Json describe(const ActionInfo& info);
Json targetFormats();
void addItemOperations(web::Module& module, const ItemKind& kind);
Automations single(std::string_view list, const Json& item);
std::filesystem::path pathField(const Json& input, std::string_view name);
ActionContext sampleContext(const Json& input, ContextKind kind, const web::Call& call);
[[noreturn]] void fail(const ActionResult& result);

}
