#include "exchange.h"

#include "formats/io.h"
#include "shared/paths.h"
#include "shared/strings.h"
#include "shared/win_handle.h"

#include <windows.h>

#include <ranges>
#include <set>

namespace mt::setup {
namespace {

constexpr wchar_t workName[] = L".setup";
constexpr wchar_t journalName[] = L"journal.json";

std::filesystem::path native(const std::filesystem::path& path) { return formats::longPath(path); }

bool present(const std::filesystem::path& path) { return GetFileAttributesW(native(path).c_str()) != INVALID_FILE_ATTRIBUTES; }

void move(const std::filesystem::path& from, const std::filesystem::path& to) {
    std::error_code error;
    std::filesystem::create_directories(native(to.parent_path()), error);
    for (int attempt = 0;; ++attempt) {
        if (MoveFileExW(native(from).c_str(), native(to).c_str(), MOVEFILE_WRITE_THROUGH)) return;
        const auto code = GetLastError();
        const bool busy = code == ERROR_SHARING_VIOLATION || code == ERROR_ACCESS_DENIED || code == ERROR_LOCK_VIOLATION;
        if (!busy || attempt == 20) throw Failure{busy ? "setup.error.busy" : "setup.error.write", wideToUtf8(to.native()).value_or("") + " (" + std::to_string(code) + ")"};
        Sleep(100);
    }
}

}

bool flushFile(const std::filesystem::path& file) {
    const auto place = native(file);
    const auto attributes = GetFileAttributesW(place.c_str());
    const bool locked = attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_READONLY);
    if (locked) SetFileAttributesW(place.c_str(), attributes & ~static_cast<DWORD>(FILE_ATTRIBUTE_READONLY));
    WinHandle handle(CreateFileW(place.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr));
    const bool saved = handle && FlushFileBuffers(handle.get());
    handle.reset();
    if (locked) SetFileAttributesW(place.c_str(), attributes);
    return saved;
}

std::filesystem::path under(const std::filesystem::path& folder, std::string_view name) {
    if (!safeName(name)) throw Failure{"setup.error.package", std::string(name)};
    auto path = std::filesystem::path(utf8ToWide(name).value_or(L""));
    return folder / path.make_preferred();
}

Exchange::Exchange(std::filesystem::path folder) : folder_(std::move(folder)), work_(folder_ / workName) {
    recover(folder_);
    discard();
    std::error_code error;
    std::filesystem::create_directories(work_, error);
    if (error) throw Failure{"setup.error.write", wideToUtf8(folder_.native()).value_or("") + " (" + std::to_string(error.value()) + ")"};
    SetFileAttributesW(work_.c_str(), FILE_ATTRIBUTE_HIDDEN);
}

std::filesystem::path Exchange::staged(std::string_view name) const { return under(work_ / L"new", name); }

void Exchange::commit(const std::vector<std::string>& added, const std::vector<std::string>& removed) {
    std::set<std::string> paths(added.begin(), added.end());
    paths.insert(removed.begin(), removed.end());
    for (const auto& name : added) if (!flushFile(staged(name))) throw Failure{"setup.error.write", name};
    Json::Array journal;
    for (const auto& name : paths) journal.push_back(Json::Object{{"path", name}, {"existed", present(under(folder_, name))}});
    std::string error;
    if (!writeFileAtomic(work_ / journalName, dumpJson(journal), &error)) throw Failure{"setup.error.write", error};
    try {
        std::size_t step = 0;
        const std::set<std::string> fresh(added.begin(), added.end());
        for (const auto& name : paths) {
            if (onStep) onStep(step++);
            const auto place = under(folder_, name);
            if (present(place)) move(place, under(work_ / L"old", name));
            if (fresh.contains(name)) move(staged(name), place);
        }
    } catch (...) {
        recover(folder_);
        throw;
    }
    if (!DeleteFileW((work_ / journalName).c_str())) {
        const auto code = GetLastError();
        recover(folder_);
        throw Failure{"setup.error.write", "journal (" + std::to_string(code) + ")"};
    }
    removeEmptyFolders(folder_, removed);
    discard();
}

void Exchange::discard() {
    std::error_code ignored;
    std::filesystem::remove_all(native(work_), ignored);
}

bool Exchange::unfinished(const std::filesystem::path& folder) { return present(folder / workName / journalName); }

void Exchange::cleanOld(const std::filesystem::path& folder) {
    if (unfinished(folder)) return;
    std::error_code ignored;
    std::filesystem::remove_all(native(folder / workName), ignored);
}

void Exchange::recover(const std::filesystem::path& folder) {
    const auto work = folder / workName;
    if (!unfinished(folder)) return;
    const auto text = readFile(work / journalName);
    const auto journal = text ? parseJson(*text) : std::nullopt;
    if (!journal || !journal->isArray()) throw Failure{"setup.error.journal", wideToUtf8(work.native()).value_or("")};
    for (const auto& entry : journal->asArray()) {
        const auto& name = entry["path"].asString();
        const auto place = under(folder, name), old = under(work / L"old", name), fresh = under(work / L"new", name);
        if (entry["existed"].asBool()) {
            if (!present(old)) continue;
            if (present(place)) move(place, fresh);
            move(old, place);
        } else if (present(place)) {
            move(place, fresh);
        }
    }
    if (!DeleteFileW((work / journalName).c_str())) throw Failure{"setup.error.write", "journal (" + std::to_string(GetLastError()) + ")"};
}

void removeEmptyFolders(const std::filesystem::path& folder, const std::vector<std::string>& names) {
    std::set<std::filesystem::path> folders;
    for (const auto& name : names)
        for (auto parent = under(folder, name).parent_path(); parent.native().size() > folder.native().size(); parent = parent.parent_path()) folders.insert(parent);
    for (const auto& path : folders | std::views::reverse) RemoveDirectoryW(native(path).c_str());
}

}
