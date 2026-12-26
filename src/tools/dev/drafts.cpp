#include "paths.h"
#include "strings.h"
#include "web/module.h"
#include "win_handle.h"

#include <windows.h>

#include <algorithm>
#include <chrono>
#include <fstream>
#include <map>
#include <mutex>

namespace mt::dev {
namespace {

constexpr std::size_t maxDraft = 15 * 1024 * 1024;
constexpr std::size_t maxHead = 256 * 1024;
constexpr std::size_t titleBytes = 400;

std::filesystem::path folder() { return dataDir() / L"drafts" / L"markdown"; }

bool goodId(std::string_view id) {
    return id.size() == 32 && std::ranges::all_of(id, [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); });
}

std::string idOf(const Json& input) {
    const auto& id = input["id"].asString();
    if (!goodId(id)) throw web::ToolError("tools.error.input");
    return id;
}

std::filesystem::path fileOf(const std::string& id) { return folder() / (id + ".draft"); }

std::wstring ownerName(const std::string& id) { return L"Local\\MultiTool.Draft." + std::wstring(id.begin(), id.end()); }

class Owned {
public:
    void claim(const std::string& id) {
        const std::lock_guard lock(mutex_);
        if (items_.contains(id)) return;
        WinHandle owner(CreateMutexW(nullptr, FALSE, ownerName(id).c_str()));
        if (!owner || GetLastError() == ERROR_ALREADY_EXISTS) throw web::ToolError("draft.busy");
        items_.emplace(id, std::move(owner));
    }

    void release(const std::string& id) {
        const std::lock_guard lock(mutex_);
        items_.erase(id);
    }

    bool taken(const std::string& id) {
        const std::lock_guard lock(mutex_);
        return !items_.contains(id) && WinHandle(OpenMutexW(SYNCHRONIZE, FALSE, ownerName(id).c_str()));
    }

private:
    std::mutex mutex_;
    std::map<std::string, WinHandle> items_;
};

Owned& owned() {
    static Owned items;
    return items;
}

std::string beginning(std::string_view text) {
    const auto start = text.find_first_not_of(" \t\r\n#*->");
    if (start == text.npos) return {};
    auto line = text.substr(start, titleBytes);
    line = line.substr(0, line.find_first_of("\r\n"));
    while (!line.empty() && !utf8ToWide(line)) line.remove_suffix(1);
    return std::string(line);
}

Json keep(const Json& input, web::Call&) {
    const auto id = idOf(input);
    const auto& text = input["text"];
    if (!text.isString() || !input["file"].isObject()) throw web::ToolError("tools.error.input");
    if (text.asString().size() > maxDraft) throw web::ToolError("draft.large");
    owned().claim(id);
    const auto now = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    const auto head = dumpJson(Json::Object{{"file", input["file"]}, {"changed", now}, {"title", beginning(text.asString())}});
    if (head.size() > maxHead) throw web::ToolError("tools.error.input");
    std::string reason;
    if (!writeFileAtomic(fileOf(id), head + "\n" + text.asString(), &reason)) throw web::ToolError("draft.failed", reason);
    return Json::Object{};
}

Json drafts(const Json&, web::Call&) {
    Json::Array items;
    std::error_code error;
    for (std::filesystem::directory_iterator item(folder(), error), end; !error && item != end; item.increment(error)) {
        const auto id = wideToUtf8(item->path().stem().native()).value_or("");
        if (item->path().extension() != L".draft" || !goodId(id) || owned().taken(id)) continue;
        std::string head(maxHead, '\0');
        std::ifstream file(item->path(), std::ios::binary);
        file.read(head.data(), static_cast<std::streamsize>(head.size()));
        head.resize(static_cast<std::size_t>(file.gcount()));
        const auto line = head.find('\n');
        const auto data = line == head.npos ? std::nullopt : parseJson(std::string_view(head).substr(0, line));
        if (!data || !data->isObject()) continue;
        items.emplace_back(Json::Object{{"id", id}, {"path", (*data)["file"]["path"]}, {"changed", (*data)["changed"]}, {"title", (*data)["title"]}});
    }
    std::ranges::sort(items, [](const Json& a, const Json& b) { return a["changed"].asInt() > b["changed"].asInt(); });
    return Json::Object{{"items", std::move(items)}};
}

Json draft(const Json& input, web::Call&) {
    const auto id = idOf(input);
    owned().claim(id);
    const auto bytes = readFile(fileOf(id));
    const auto line = bytes ? bytes->find('\n') : std::string::npos;
    const auto data = line == std::string::npos ? std::nullopt : parseJson(std::string_view(*bytes).substr(0, line));
    if (!data || !data->isObject()) {
        owned().release(id);
        throw web::ToolError("draft.gone");
    }
    return Json::Object{{"text", bytes->substr(line + 1)}, {"file", (*data)["file"]}};
}

Json leave(const Json& input, web::Call&) {
    owned().release(idOf(input));
    return Json::Object{};
}

Json forget(const Json& input, web::Call&) {
    const auto id = idOf(input);
    owned().claim(id);
    std::error_code error;
    std::filesystem::remove(fileOf(id), error);
    if (error) throw web::ToolError("tools.error.io", std::to_string(error.value()));
    owned().release(id);
    return Json::Object{};
}

}

void addDrafts(web::Module& module) {
    module.operations["dev.markdown.keep"] = keep;
    module.operations["dev.markdown.drafts"] = drafts;
    module.operations["dev.markdown.draft"] = draft;
    module.operations["dev.markdown.leave"] = leave;
    module.operations["dev.markdown.forget"] = forget;
}

}
