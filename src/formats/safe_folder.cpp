#include "safe_folder.h"

#include "detail.h"
#include "shared/strings.h"
#include "shared/win_handle.h"

#include <windows.h>

#include <algorithm>
#include <map>

namespace mt::formats {

namespace {

constexpr std::size_t maxPartLength = 240;
constexpr std::size_t maxFolderDepth = 256;
constexpr std::size_t maxPathLength = 32000;
constexpr std::size_t maxFolders = 1000000;

std::wstring upperCase(std::wstring_view text) {
    std::wstring result(text);
    if (!result.empty()) {
        LCMapStringEx(LOCALE_NAME_INVARIANT, LCMAP_UPPERCASE, text.data(), static_cast<int>(text.size()), result.data(),
            static_cast<int>(result.size()), nullptr, nullptr, 0);
    }
    return result;
}

bool isDeviceName(std::wstring_view part) {
    std::wstring stem = upperCase(part.substr(0, part.find(L'.')));
    while (!stem.empty() && stem.back() == L' ') stem.pop_back();
    if (stem == L"CON" || stem == L"PRN" || stem == L"AUX" || stem == L"NUL" || stem == L"CONIN$" || stem == L"CONOUT$") return true;
    if (stem.size() != 4 || (!stem.starts_with(L"COM") && !stem.starts_with(L"LPT"))) return false;
    const wchar_t last = stem[3];
    return (last >= L'0' && last <= L'9') || last == L'\u00B9' || last == L'\u00B2' || last == L'\u00B3';
}

bool isForbidden(wchar_t letter) {
    if (letter < 0x20 || letter == 0x7F) return true;
    if ((letter >= 0x200E && letter <= 0x200F) || (letter >= 0x202A && letter <= 0x202E) || (letter >= 0x2066 && letter <= 0x2069)) return true;
    return std::wstring_view(L"<>:\"|?*").find(letter) != std::wstring_view::npos;
}

void trimEnd(std::wstring& part) {
    while (!part.empty() && (part.back() == L'.' || part.back() == L' ')) part.pop_back();
}

std::wstring safePart(std::wstring_view source) {
    std::wstring part(source);
    std::replace_if(part.begin(), part.end(), isForbidden, L'_');
    trimEnd(part);
    if (part.empty()) return L"_";
    if (part.size() > maxPartLength) {
        const std::size_t dot = part.rfind(L'.');
        const std::wstring extension = dot != part.npos && part.size() - dot <= 16 ? part.substr(dot) : std::wstring{};
        std::size_t kept = maxPartLength - extension.size();
        if (IS_HIGH_SURROGATE(part[kept - 1])) --kept;
        part.resize(kept);
        if (extension.empty()) trimEnd(part);
        part += extension;
        if (part.empty()) return L"_";
    }
    if (isDeviceName(part)) part.insert(part.begin(), L'_');
    return part;
}

struct Attributes {
    bool exists = false;
    bool directory = false;
    bool link = false;
};

Attributes attributesOf(const std::filesystem::path& path) {
    WIN32_FIND_DATAW data{};
    const HANDLE search = FindFirstFileW(path.c_str(), &data);
    if (search == INVALID_HANDLE_VALUE) return {GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES, false, false};
    FindClose(search);
    const bool reparse = data.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT;
    return {true, (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0, reparse && IsReparseTagNameSurrogate(data.dwReserved0)};
}

[[noreturn]] void failFolder(const std::filesystem::path& path, DWORD code = GetLastError()) {
    detail::fail(code == ERROR_DISK_FULL ? "file.disk_full" : "file.create",
        wideToUtf8(path.native()).value_or("?") + " (" + std::to_string(code) + ")");
}

}

Result<SafeName> safeRelativeName(std::string_view utf8Name) {
    return detail::guarded([&] {
        const auto wide = utf8ToWide(utf8Name);
        const std::string name(utf8Name);
        if (!wide || wide->empty() || wide->find(L'\0') != wide->npos) detail::fail("unsafe_path", name);
        const auto separator = [](wchar_t letter) { return letter == L'/' || letter == L'\\'; };
        const std::wstring_view text = *wide;
        if (separator(text[0])) detail::fail("unsafe_path", name);
        if (text.size() >= 2 && text[1] == L':' && ((text[0] | 32) >= L'a' && (text[0] | 32) <= L'z')) detail::fail("unsafe_path", name);
        SafeName result;
        for (std::size_t position = 0; position < text.size();) {
            const std::size_t end = static_cast<std::size_t>(std::find_if(text.begin() + static_cast<std::ptrdiff_t>(position), text.end(), separator) - text.begin());
            const std::wstring_view part = text.substr(position, end - position);
            position = end + 1;
            if (part.empty() || part == L".") continue;
            if (part == L"..") detail::fail("unsafe_path", name);
            result.parts.push_back(safePart(part));
            result.changed = result.changed || result.parts.back() != part;
        }
        if (result.parts.empty()) detail::fail("unsafe_path", name);
        return result;
    });
}

Status checkExtractLimits(const ExtractLimits& limits, std::uint64_t entries, std::uint64_t totalBytes, std::uint64_t packedBytes) {
    return detail::guarded([&] {
        if (entries > limits.maxEntries) detail::fail("too_many_files", std::to_string(limits.maxEntries));
        if (totalBytes > limits.maxTotalBytes) detail::fail("too_large", std::to_string(limits.maxTotalBytes));
        if (totalBytes > limits.ratioAllowance && totalBytes / std::max<std::uint64_t>(packedBytes, 1) >= limits.maxRatio) {
            detail::fail("suspicious_ratio", std::to_string(totalBytes / std::max<std::uint64_t>(packedBytes, 1)));
        }
    });
}

struct SafeFolder::State {
    std::filesystem::path root;
    std::map<std::wstring, std::filesystem::path> directories;
    std::vector<std::filesystem::path> createdDirectories;
    std::vector<std::filesystem::path> createdFiles;
    bool kept = false;

    ~State() {
        if (kept) return;
        for (const auto& file : createdFiles) DeleteFileW(file.c_str());
        for (auto place = createdDirectories.rbegin(); place != createdDirectories.rend(); ++place) RemoveDirectoryW(place->c_str());
    }

    void createRoot(const std::filesystem::path& folder) {
        if (folder.empty() || folder == folder.parent_path()) return;
        const DWORD attributes = GetFileAttributesW(folder.c_str());
        if (attributes != INVALID_FILE_ATTRIBUTES) {
            if (!(attributes & FILE_ATTRIBUTE_DIRECTORY)) failFolder(folder, ERROR_ALREADY_EXISTS);
            return;
        }
        createRoot(folder.parent_path());
        if (CreateDirectoryW(folder.c_str(), nullptr)) createdDirectories.push_back(folder);
        else if (GetLastError() != ERROR_ALREADY_EXISTS) failFolder(folder);
    }

    std::filesystem::path createDirectory(const std::filesystem::path& parent, const std::wstring& part) {
        for (int number = 1; number < 10000; ++number) {
            const std::filesystem::path path = parent / (number == 1 ? part : part + L" (" + std::to_wstring(number) + L")");
            if (CreateDirectoryW(path.c_str(), nullptr)) {
                createdDirectories.push_back(path);
                return path;
            }
            const DWORD code = GetLastError();
            if (code != ERROR_ALREADY_EXISTS && code != ERROR_FILE_EXISTS) failFolder(path, code);
            const Attributes existing = attributesOf(path);
            if (existing.directory && !existing.link) return path;
        }
        failFolder(parent / part, ERROR_ALREADY_EXISTS);
    }

    std::filesystem::path directoryFor(const std::vector<std::wstring>& parts, std::size_t count, const std::stop_token& stop) {
        std::size_t length = 0;
        for (const auto& part : parts) length += part.size() + 1;
        if (parts.size() > maxFolderDepth || length > maxPathLength) detail::fail("path_too_long", wideToUtf8(parts.back()).value_or("?"));
        std::filesystem::path current = root;
        std::wstring key;
        for (std::size_t index = 0; index < count; ++index) {
            key += L'\\' + upperCase(parts[index]);
            const auto known = directories.find(key);
            if (known != directories.end()) {
                current = known->second;
                continue;
            }
            detail::checkStop(stop);
            if (createdDirectories.size() >= maxFolders) detail::fail("too_many_files", std::to_string(maxFolders));
            current = createDirectory(current, parts[index]);
            directories.emplace(key, current);
        }
        return current;
    }
};

SafeFolder::SafeFolder(std::unique_ptr<State> state) : state_(std::move(state)) {}
SafeFolder::~SafeFolder() = default;

Result<std::unique_ptr<SafeFolder>> SafeFolder::open(const std::filesystem::path& folder) {
    return detail::guarded([&] {
        auto state = std::make_unique<State>();
        state->root = longPath(folder);
        state->createRoot(state->root);
        return std::unique_ptr<SafeFolder>(new SafeFolder(std::move(state)));
    });
}

Result<std::filesystem::path> SafeFolder::addDirectory(std::string_view utf8Name, std::stop_token stop) {
    return detail::guarded([&] {
        const SafeName name = detail::need(safeRelativeName(utf8Name));
        return state_->directoryFor(name.parts, name.parts.size(), stop);
    });
}

Result<std::filesystem::path> SafeFolder::addFile(std::string_view utf8Name, ByteSource& content,
    std::optional<std::int64_t> modifiedUnix, std::stop_token stop, const std::function<void(std::uint64_t)>& progress) {
    return detail::guarded([&] {
        const SafeName name = detail::need(safeRelativeName(utf8Name));
        const std::filesystem::path directory = state_->directoryFor(name.parts, name.parts.size() - 1, stop);
        auto file = detail::need(OutputFile::create(directory / name.parts.back()));
        detail::need(copyAll(content, *file, stop, progress));
        if (modifiedUnix) {
            const Status timed = file->setModifiedTime(*modifiedUnix);
            if (!timed && timed.error().key != "error.formats.file.time") detail::need(timed);
        }
        auto path = detail::need(file->commit());
        state_->createdFiles.push_back(longPath(path));
        return path;
    });
}

void SafeFolder::keep() {
    state_->kept = true;
}

}
