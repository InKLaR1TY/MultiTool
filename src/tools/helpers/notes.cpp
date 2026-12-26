#include "store.h"

#include "shared/paths.h"
#include "shared/strings.h"

#include <shellapi.h>

#include <algorithm>

namespace mt::helpers {
namespace {

namespace fs = std::filesystem;

constexpr std::size_t noteLimit = 8 * 1024 * 1024;
constexpr std::size_t titleLimit = 120;
constexpr std::size_t draftLimit = 20;

fs::path folder(bool trash) {
    const auto notes = dataDir() / L"notes";
    return trash ? notes / L"trash" : notes;
}

bool ownName(std::wstring_view name) {
    return !name.empty() && name.size() <= 64 && std::ranges::all_of(name, [](wchar_t c) { return (c >= L'0' && c <= L'9') || (c >= L'a' && c <= L'z') || c == L'-'; });
}

fs::path noteFile(const Json& id, bool trash) {
    const auto name = wide(id.asString());
    if (!ownName(name)) throw web::ToolError("tools.error.input");
    return folder(trash) / (name + L".txt");
}

std::string contents(const fs::path& file) {
    std::string error;
    FileReadStatus status{};
    auto bytes = readFile(file, &error, &status);
    if (status == FileReadStatus::Missing) throw web::ToolError("gone");
    if (!bytes) throw web::ToolError(status == FileReadStatus::TooLarge ? "tools.error.too_large" : "tools.error.io", error);
    if (bytes->starts_with("\xEF\xBB\xBF")) bytes->erase(0, 3);
    if (!utf8ToWide(*bytes)) throw web::ToolError("tools.error.io", "UTF-8");
    return std::move(*bytes);
}

std::int64_t changed(const fs::path& file) {
    WIN32_FILE_ATTRIBUTE_DATA data{};
    if (!GetFileAttributesExW(file.c_str(), GetFileExInfoStandard, &data)) return 0;
    return ((static_cast<std::int64_t>(data.ftLastWriteTime.dwHighDateTime) << 32 | data.ftLastWriteTime.dwLowDateTime) - 116444736000000000) / 10000;
}

std::vector<std::pair<std::wstring, fs::path>> files(bool trash) {
    std::vector<std::pair<std::wstring, fs::path>> result;
    std::error_code error;
    for (fs::directory_iterator entry(folder(trash), error), end; !error && entry != end; entry.increment(error)) {
        const auto& path = entry->path();
        if (path.extension() == L".txt" && ownName(path.stem().native()) && entry->is_regular_file(error)) result.emplace_back(path.stem().native(), path);
        error.clear();
    }
    return result;
}

std::pair<std::string, std::string> heading(std::string_view text) {
    std::vector<std::string> lines;
    while (!text.empty() && lines.size() < 2) {
        const auto end = std::min(text.find('\n'), text.size());
        auto line = wide(text.substr(0, end));
        text.remove_prefix(std::min(end + 1, text.size()));
        while (!line.empty() && iswspace(line.front())) line.erase(0, 1);
        while (!line.empty() && iswspace(line.back())) line.pop_back();
        if (line.empty()) continue;
        if (line.size() > titleLimit) line.resize(IS_HIGH_SURROGATE(line[titleLimit - 1]) ? titleLimit - 1 : titleLimit);
        lines.push_back(narrow(line));
    }
    lines.resize(2);
    return {lines[0], lines[1]};
}

Json list(const Json& input, web::Call& call) {
    const bool trash = input["trash"].asBool();
    const auto query = wide(input["query"].asString());
    std::vector<std::pair<std::int64_t, Json>> found;
    for (const auto& [id, path] : files(trash)) {
        web::stopIfAsked(call);
        std::string text;
        try { text = contents(path); } catch (const web::ToolError&) { continue; }
        if (!query.empty()) {
            const auto whole = wide(text);
            if (FindStringOrdinal(FIND_FROMSTART, whole.data(), static_cast<int>(whole.size()), query.data(), static_cast<int>(query.size()), TRUE) < 0) continue;
        }
        const auto time = changed(path);
        auto [title, preview] = heading(text);
        found.emplace_back(time, Json::Object{{"id", narrow(id)}, {"title", std::move(title)}, {"preview", std::move(preview)}, {"changed", time}});
    }
    std::ranges::sort(found, [](const auto& a, const auto& b) { return a.first != b.first ? a.first > b.first : a.second["id"].asString() > b.second["id"].asString(); });
    Json::Array notes;
    for (auto& [time, note] : found) notes.push_back(std::move(note));
    return Json::Object{{"notes", std::move(notes)}, {"trash", files(true).size()}};
}

Json read(const Json& input, web::Call&) {
    auto text = contents(noteFile(input["id"], input["trash"].asBool()));
    const auto mark = stamp(text);
    return Json::Object{{"id", input["id"]}, {"text", std::move(text)}, {"stamp", mark}};
}

std::string freshId() {
    SYSTEMTIME now{};
    GetLocalTime(&now);
    char text[32]{};
    sprintf_s(text, "%04d%02d%02d-%02d%02d%02d-", now.wYear, now.wMonth, now.wDay, now.wHour, now.wMinute, now.wSecond);
    return text + newId().substr(0, 8);
}

Json save(const Json& input, web::Call&) {
    const auto& text = textField(input, "text", noteLimit);
    wide(text);
    const Lock lock(L"notes");
    Json id = input["id"];
    if (id.asString().empty()) id = freshId();
    else if (stamp(contents(noteFile(id, false))) != input["base"].asString()) throw web::ToolError("conflict");
    const auto file = noteFile(id, false);
    writeFile(file, text);
    return Json::Object{{"id", id}, {"stamp", stamp(text)}, {"changed", changed(file)}};
}

Json move(const Json& id, bool toTrash) {
    const Lock lock(L"notes");
    const auto from = noteFile(id, !toTrash), to = noteFile(id, toTrash);
    std::error_code error;
    if (!fs::exists(from, error)) throw web::ToolError("gone");
    fs::create_directories(folder(toTrash), error);
    if (!MoveFileExW(from.c_str(), to.c_str(), MOVEFILE_WRITE_THROUGH)) throw web::ToolError("tools.error.io", std::to_string(GetLastError()));
    return Json::Object{};
}

fs::path draftFile(const Json& key) {
    const auto name = wide(key.asString());
    if (!ownName(name)) throw web::ToolError("tools.error.input");
    return folder(false) / L"drafts" / (name + L".json");
}

Json draftSave(const Json& input, web::Call&) {
    const auto file = draftFile(input["key"]);
    const auto& text = textField(input, "text", noteLimit);
    if (!input["id"].asString().empty()) noteFile(input["id"], false);
    writeFile(file, dumpJson(Json::Object{{"id", input["id"].asString()}, {"base", textField(input, "base", 64)}, {"text", text}}));
    return Json::Object{};
}

Json draftList(const Json&, web::Call&) {
    std::vector<std::pair<std::int64_t, Json>> found;
    std::error_code error;
    for (fs::directory_iterator entry(folder(false) / L"drafts", error), end; !error && entry != end; entry.increment(error)) {
        const auto& path = entry->path();
        if (path.extension() != L".json" || !ownName(path.stem().native())) continue;
        const auto bytes = readFile(path);
        auto draft = bytes ? parseJson(*bytes) : std::nullopt;
        if (!draft || !(*draft)["text"].isString() || !(*draft)["id"].isString() || !(*draft)["base"].isString()) continue;
        (*draft)["key"] = narrow(path.stem().native());
        found.emplace_back(changed(path), std::move(*draft));
    }
    std::ranges::stable_sort(found, {}, [](const auto& item) { return item.first; });
    Json::Array drafts;
    for (auto& [time, draft] : found) if (drafts.size() < draftLimit) drafts.push_back(std::move(draft));
    return Json::Object{{"drafts", std::move(drafts)}};
}

Json draftDrop(const Json& input, web::Call&) {
    const auto file = draftFile(input["key"]);
    if (!DeleteFileW(file.c_str()))
        if (const auto code = GetLastError(); code != ERROR_FILE_NOT_FOUND && code != ERROR_PATH_NOT_FOUND) throw web::ToolError("tools.error.io", std::to_string(code));
    return Json::Object{};
}

Json purge(const Json&, web::Call& call) {
    const Lock lock(L"notes");
    std::wstring names;
    for (const auto& [id, path] : files(true)) names += path.native() + L'\0';
    if (names.empty()) return Json::Object{};
    names += L'\0';
    SHFILEOPSTRUCTW operation{};
    operation.hwnd = call.window;
    operation.wFunc = FO_DELETE;
    operation.pFrom = names.c_str();
    operation.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_NOERRORUI | FOF_SILENT;
    if (const auto code = SHFileOperationW(&operation); code || operation.fAnyOperationsAborted) throw web::ToolError("tools.error.io", std::to_string(code));
    return Json::Object{};
}

Json exportOne(const Json& input, web::Call&) {
    writeFile(chosenPath(input), windowsLines(contents(noteFile(input["id"], false))));
    return Json::Object{};
}

Json exportAll(const Json& input, web::Call& call) {
    const auto target = chosenPath(input);
    std::int64_t count = 0;
    for (const auto& [id, path] : files(false)) {
        web::stopIfAsked(call);
        const auto text = contents(path);
        auto name = wide(heading(text).first).substr(0, 60);
        for (auto& c : name) if (c < 32 || std::wstring_view(L"\\/:*?\"<>|").find(c) != std::wstring_view::npos) c = L' ';
        while (!name.empty() && (name.back() == L' ' || name.back() == L'.' || IS_HIGH_SURROGATE(name.back()))) name.pop_back();
        const auto stem = id.substr(0, 8) + (name.empty() ? L"" : L" " + name);
        auto file = target / (stem + L".txt");
        std::error_code error;
        for (int n = 2; fs::exists(file, error); ++n) file = target / (stem + L" (" + std::to_wstring(n) + L").txt");
        writeFile(file, windowsLines(text));
        ++count;
    }
    return Json::Object{{"count", count}};
}

}

void addNotes(web::Module& module) {
    auto& operations = module.operations;
    operations["help.notes.list"] = list;
    operations["help.notes.read"] = read;
    operations["help.notes.save"] = save;
    operations["help.notes.delete"] = [](const Json& input, web::Call&) { return move(input["id"], true); };
    operations["help.notes.restore"] = [](const Json& input, web::Call&) { return move(input["id"], false); };
    operations["help.notes.purge"] = purge;
    operations["help.notes.draft_save"] = draftSave;
    operations["help.notes.draft_list"] = draftList;
    operations["help.notes.draft_drop"] = draftDrop;
    operations["help.notes.export"] = exportOne;
    operations["help.notes.export_all"] = exportAll;
}

}
