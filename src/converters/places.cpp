#include "parts.h"

#include "engines/engines.h"
#include "shared/i18n.h"
#include "shared/strings.h"

#include <windows.h>
#include <objbase.h>

#include <algorithm>
#include <format>

namespace mt::converters {

WorkFolder::WorkFolder(const std::filesystem::path& parent) {
    GUID id{};
    if (FAILED(CoCreateGuid(&id))) return;
    auto folder = parent / std::format(L".multitool-{:08x}{:04x}{:04x}", id.Data1, id.Data2, id.Data3);
    if (!CreateDirectoryW(folder.c_str(), nullptr)) return;
    SetFileAttributesW(folder.c_str(), FILE_ATTRIBUTE_HIDDEN);
    path_ = std::move(folder);
    marker_ = TempMarker(path_);
}

WorkFolder::~WorkFolder() {
    std::error_code error;
    if (path_.empty()) return;
    std::filesystem::remove_all(path_, error);
    if (!error) marker_.release();
}

std::filesystem::path freePath(const std::filesystem::path& wanted) {
    const auto folder = wanted.parent_path();
    const auto extension = std::filesystem::is_directory(wanted) ? std::filesystem::path{} : wanted.extension();
    const auto stem = extension.empty() ? wanted.filename() : wanted.stem();
    for (unsigned index = 1; index < 10000; ++index) {
        auto candidate = index == 1 ? wanted : folder / (stem.native() + L" (" + std::to_wstring(index) + L")" + extension.native());
        if (GetFileAttributesW(candidate.c_str()) == INVALID_FILE_ATTRIBUTES) return candidate;
    }
    return {};
}

std::filesystem::path moveTo(const std::filesystem::path& file, const std::filesystem::path& wanted) {
    for (unsigned attempt = 0; attempt < 8; ++attempt) {
        const auto target = freePath(wanted);
        if (target.empty()) return {};
        if (MoveFileExW(file.c_str(), target.c_str(), MOVEFILE_WRITE_THROUGH)) return target;
        const auto code = GetLastError();
        if (code != ERROR_ALREADY_EXISTS && code != ERROR_FILE_EXISTS) return {};
    }
    return {};
}

std::filesystem::path engine(std::string_view id) {
    const auto found = findEngine(id);
    return found.state == EngineState::Ready ? found.path : std::filesystem::path{};
}

std::filesystem::path outputFolder(const ActionContext& context) {
    if (!context.outputDirectory.empty()) return extendedPath(context.outputDirectory);
    return extendedPath(std::filesystem::absolute(context.files.front())).parent_path();
}

std::filesystem::path beside(const ActionContext& context, std::wstring_view suffix, std::wstring_view extension) {
    const auto stem = std::filesystem::path(context.files.front()).stem().native();
    return freePath(outputFolder(context) / (stem + std::wstring(suffix) + std::wstring(extension)));
}

std::wstring suffix(std::string_view key) {
    return L" - " + utf8ToWide(tr("tool.suffix." + std::string(key))).value_or(L"");
}

std::filesystem::path temporaryFolder() {
    std::error_code error;
    return std::filesystem::temp_directory_path(error);
}

ocr::Options readingOptions(std::stop_token stop) {
    ocr::Options options;
    options.language = ocr::readableLanguage();
    options.control.stop = stop;
    return options;
}

ActionResult toolFailed(std::string_view key, std::string detail) {
    ActionResult result;
    result.errorKey = key;
    result.errorDetail = std::move(detail);
    return result;
}

ActionResult toolDone(std::vector<std::filesystem::path> outputs) {
    ActionResult result;
    result.ok = true;
    for (auto& path : outputs) {
        auto name = path.native();
        if (name.starts_with(L"\\\\?\\UNC\\")) name.replace(0, 8, L"\\\\");
        else if (name.starts_with(L"\\\\?\\")) name.erase(0, 4);
        path = std::move(name);
    }
    result.outputs = std::move(outputs);
    return result;
}

}
