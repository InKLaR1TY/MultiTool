#include "common.h"

#include <winnetwk.h>

namespace mt::files {
namespace {

std::wstring share(const std::wstring& path) {
    if (path.starts_with(L"\\\\")) return path;
    wchar_t name[2048]{};
    DWORD size = 2048;
    if (WNetGetConnectionW(path.substr(0, 2).c_str(), name, &size) != NO_ERROR) return {};
    return path.size() <= 3 ? std::wstring(name) : name + path.substr(2);
}

std::wstring shortForm(const std::wstring& path) {
    std::wstring text(32768, L'\0');
    const auto size = GetShortPathNameW(extended(path).c_str(), text.data(), static_cast<DWORD>(text.size()));
    if (!size || size >= text.size()) return {};
    text.resize(size);
    if (text.starts_with(L"\\\\?\\UNC\\")) return L"\\\\" + text.substr(8);
    return text.starts_with(L"\\\\?\\") ? text.substr(4) : text;
}

Json resolve(const Json& input, web::Call& call) {
    Json::Array items;
    for (const auto& path : pathsFrom(input["paths"])) {
        web::stopIfAsked(call);
        const auto entry = describe(path);
        const auto brief = entry ? shortForm(path) : std::wstring();
        items.push_back(Json::Object{{"path", narrow(path)}, {"directory", entry && entry->folder()}, {"exists", entry.has_value()}, {"unc", narrow(share(path))},
            {"short", brief == path ? std::string() : narrow(brief)}});
    }
    return Json::Object{{"items", std::move(items)}};
}

}

void addPaths(web::Module& module) { module.operations["file.paths.resolve"] = resolve; }

}
