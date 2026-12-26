#include "internal.h"

#include "shared/strings.h"

#include <objbase.h>

#include <algorithm>
#include <array>
#include <limits>

namespace mt::archive::detail {

[[noreturn]] void fail(std::string_view reason, std::string detail) {
    throw Failure{{"error.archive." + std::string(reason), std::move(detail)}};
}

[[noreturn]] void rethrowFormat(const Error& error) {
    const std::string_view key = error.key;
    if (key.starts_with("error.archive.")) throw Failure{error};
    if (key == formats::cancelledKey) fail("cancelled");
    if (key.ends_with(".encrypted")) fail("password");
    if (key.ends_with(".method") || key.ends_with(".multi_volume")) fail("unsupported");
    if (key.ends_with(".unsafe_path")) fail("unsafe_path");
    if (key.ends_with(".link")) fail("link");
    if (key.ends_with(".too_large") || key.ends_with(".too_many_files") || key.ends_with(".path_too_long") ||
        key.ends_with(".total_size")) fail("limit");
    if (key.starts_with("error.formats.file.")) fail("io", error.detail);
    fail("invalid");
}

void checkStop(const Options& options) {
    if (options.stop.stop_requested()) fail("cancelled");
}

void report(const Options& options, Stage stage, std::uint64_t bytes, std::optional<std::uint64_t> total) {
    checkStop(options);
    if (options.progress) options.progress({stage, bytes, total});
    checkStop(options);
}

void checkRatio(std::uint64_t bytes, std::uint64_t packed, const Limits& limits) {
    if (bytes > limits.ratioAllowance && bytes / std::max<std::uint64_t>(packed, 1) >= limits.maxRatio) fail("ratio");
}

std::string utf8(std::wstring_view value) {
    auto text = mt::wideToUtf8(value);
    if (!text) fail("unsafe_path");
    return std::move(*text);
}

std::wstring wide(std::string_view value) {
    auto text = mt::utf8ToWide(value);
    if (!text) fail("unsafe_path");
    return std::move(*text);
}

fs::path fullPath(const fs::path& path) {
    if (path.empty() || path.native().find(L'\0') != std::wstring::npos) fail("unsafe_path");
    auto full = fs::absolute(path).lexically_normal().make_preferred();
    auto name = full.native();
    if (name.starts_with(L"\\\\?\\UNC\\")) name.replace(0, 8, L"\\\\");
    else if (name.starts_with(L"\\\\?\\")) name.erase(0, 4);
    if (name.starts_with(L"\\\\.\\") || name.starts_with(L"\\\\?\\") || name.starts_with(L"\\??\\"))
        fail("unsafe_path");
    const fs::path normalized(name);
    if (!normalized.is_absolute() || normalized.relative_path().native().find(L':') != std::wstring::npos) fail("unsafe_path");
    return normalized;
}

fs::path relativeName(std::string_view name, const Limits& limits) {
    if (name.size() > pathLimit) fail("limit");
    const auto safe = need(formats::safeRelativeName(name));
    if (safe.changed) {
        std::string plain(name);
        std::ranges::replace_if(plain, [](char c) { return std::string_view(":?*\"<>|").find(c) != std::string_view::npos; }, '_');
        if (need(formats::safeRelativeName(plain)).changed) fail("unsafe_path");
    }
    if (safe.parts.size() > limits.maxDepth || safe.parts.size() > 128) fail("limit");
    fs::path result;
    for (const auto& part : safe.parts) result /= part;
    return result;
}

fs::path archiveStem(const fs::path& input, const Limits& limits) {
    auto name = input.filename();
    if (volumeNumber(name)) name = name.stem();
    const auto extension = name.extension().native();
    name = name.stem();
    if ((mt::equalsIgnoreCase(extension, L".gz") || mt::equalsIgnoreCase(extension, L".bz2") ||
        mt::equalsIgnoreCase(extension, L".xz") || mt::equalsIgnoreCase(extension, L".zst")) &&
        mt::equalsIgnoreCase(name.extension().native(), L".tar")) name = name.stem();
    if (name.empty() || name == L".") name = L"archive";
    return relativeName(utf8(name.native()), limits);
}

DWORD attributes(const fs::path& path) {
    return GetFileAttributesW(formats::longPath(path).c_str());
}

void checkAncestors(const fs::path& path) {
    for (auto directory = path; directory != directory.parent_path(); directory = directory.parent_path()) {
        const auto flags = attributes(directory);
        if (flags == INVALID_FILE_ATTRIBUTES) fail("io");
        if (flags & FILE_ATTRIBUTE_REPARSE_POINT) fail("link");
        if (!(flags & FILE_ATTRIBUTE_DIRECTORY)) fail("io");
    }
}

bool isRegularFile(const fs::path& path) {
    const auto flags = attributes(path);
    return flags != INVALID_FILE_ATTRIBUTES &&
        !(flags & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_DEVICE));
}

std::size_t readSome(ByteSource& source, std::span<std::uint8_t> bytes) {
    const auto count = need(source.read(bytes));
    if (count > bytes.size()) fail("invalid");
    return count;
}

void readExact(ByteSource& source, std::span<std::uint8_t> bytes) {
    while (!bytes.empty()) {
        const auto count = readSome(source, bytes);
        if (!count) fail("invalid");
        bytes = bytes.subspan(count);
    }
}

Result<std::size_t> SizedSource::read(std::span<std::uint8_t> bytes) {
    return guard([&]() -> std::size_t {
        if (bytes.empty()) return 0;
        if (!remaining_) {
            if (checkEnd_ && readSome(source_, bytes.first(1))) fail("invalid");
            return 0;
        }
        const auto count = readSome(source_, bytes.first(static_cast<std::size_t>(std::min<std::uint64_t>(remaining_, bytes.size()))));
        if (!count) fail("invalid");
        remaining_ -= count;
        return count;
    });
}

bool OrdinalLess::operator()(const fs::path& left, const fs::path& right) const {
    const auto& a = left.native();
    const auto& b = right.native();
    return CompareStringOrdinal(a.data(), static_cast<int>(a.size()), b.data(), static_cast<int>(b.size()), TRUE)
        == CSTR_LESS_THAN;
}

void Manifest::addNode(const fs::path& path, Node node) {
    const auto [position, added] = nodes_.try_emplace(path, node);
    if (!added) {
        auto& old = position->second;
        if (position->first.native() != path.native() || !old.directory || !node.directory ||
            (old.explicitEntry && node.explicitEntry)) fail("duplicate");
        old.explicitEntry |= node.explicitEntry;
        return;
    }
    nameBytes_ += path.native().size() * sizeof(wchar_t);
    if (nodes_.size() > options_.limits.maxEntries || nameBytes_ > metadataLimit) fail("limit");
}

fs::path Manifest::add(Entry entry) {
    checkStop(options_);
    auto path = relativeName(entry.name, options_.limits);
    if (entry.directory && entry.size) fail("invalid");
    if (entry.size > options_.limits.maxEntryBytes || entry.size > options_.limits.maxOutputBytes - bytes_)
        fail("limit");
    bytes_ += entry.size;
    if (packed_) checkRatio(bytes_, packed_, options_.limits);
    for (auto parent = path.parent_path(); !parent.empty(); parent = parent.parent_path())
        addNode(parent, {true, false, 0});
    addNode(path, {entry.directory, true, entry.size});
    entry.name = utf8(path.generic_wstring());
    entries_.push_back(std::move(entry));
    return path;
}

TempDirectory::TempDirectory(const fs::path& parent) {
    GUID id{};
    std::array<wchar_t, 40> text{};
    if (CoCreateGuid(&id) != S_OK || !StringFromGUID2(id, text.data(), static_cast<int>(text.size()))) fail("io");
    path_ = parent / (std::wstring(L".mt-archive-") + text.data());
    if (!CreateDirectoryW(formats::longPath(path_).c_str(), nullptr)) fail("io");
    marker_ = TempMarker(formats::longPath(path_));
}

TempDirectory::~TempDirectory() {
    try {
        std::error_code error;
        fs::remove_all(formats::longPath(path_), error);
        if (!error) marker_.release();
    } catch (...) {
    }
}

fs::path publish(const fs::path& from, const fs::path& target, bool directory) {
    auto name = target;
    const auto source = formats::longPath(from);
    for (unsigned number = 1; number <= 10000; ++number) {
        if (number > 1) {
            const auto stem = directory ? target.filename() : target.stem();
            const auto extension = directory ? std::wstring{} : target.extension().native();
            name = target.parent_path() / (stem.native() + L" (" + std::to_wstring(number) + L")" + extension);
        }
        if (MoveFileExW(source.c_str(), formats::longPath(name).c_str(), 0)) return name;
        const auto error = GetLastError();
        if (error != ERROR_ALREADY_EXISTS && error != ERROR_FILE_EXISTS && attributes(name) == INVALID_FILE_ATTRIBUTES)
            fail("io", std::to_string(error));
    }
    fail("destination");
}

void verifyTree(const fs::path& root, const Manifest& manifest, const Options& options) {
    const auto longRoot = formats::longPath(root);
    std::size_t count = 0;
    for (const auto& file : fs::recursive_directory_iterator(longRoot)) {
        checkStop(options);
        const auto flags = attributes(file.path());
        if (flags == INVALID_FILE_ATTRIBUTES) fail("io");
        if (flags & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DEVICE)) fail("link");
        const auto path = file.path().lexically_relative(longRoot).make_preferred();
        const auto checked = relativeName(utf8(path.generic_wstring()), options.limits);
        const auto found = manifest.nodes().find(checked);
        const bool directory = (flags & FILE_ATTRIBUTE_DIRECTORY) != 0;
        if (found == manifest.nodes().end() || found->first.native() != checked.native() ||
            found->second.directory != directory || (!directory && file.file_size() != found->second.size)) fail("invalid");
        if (!directory) {
            const WinHandle handle(CreateFileW(file.path().c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ, nullptr,
                OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
            BY_HANDLE_FILE_INFORMATION info{};
            if (!handle || !GetFileInformationByHandle(handle.get(), &info)) fail("io");
            if (info.nNumberOfLinks != 1 || (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) fail("link");
        }
        ++count;
    }
    if (count != manifest.nodes().size()) fail("invalid");
}

std::size_t topLevelCount(const Manifest& manifest) {
    return static_cast<std::size_t>(std::ranges::count_if(manifest.nodes(), [](const auto& node) { return !node.first.has_parent_path(); }));
}

std::vector<fs::path> publishTree(const fs::path& payload, const fs::path& target,
    const fs::path& input, const Manifest& manifest, const Options& options) {
    fs::path root;
    bool multiple = false;
    for (const auto& [path, node] : manifest.nodes()) {
        checkStop(options);
        if (path.has_parent_path()) continue;
        if (root.empty()) root = path;
        else {
            multiple = true;
            break;
        }
    }
    if (root.empty()) fail("empty");
    checkAncestors(target);
    checkStop(options);
    std::vector<fs::path> outputs(1);
    if (multiple) outputs.front() = publish(payload, target / archiveStem(input, options.limits), true);
    else outputs.front() = publish(payload / root, target / root, manifest.nodes().at(root).directory);
    return outputs;
}

std::uint64_t volumeNumber(const fs::path& path) {
    const auto extension = path.extension().native();
    if (extension.size() < 4 || extension.size() > 6) return 0;
    std::uint64_t number = 0;
    for (const auto ch : std::wstring_view(extension).substr(1)) {
        if (ch < L'0' || ch > L'9') return 0;
        number = number * 10 + static_cast<unsigned>(ch - L'0');
    }
    return number;
}

std::vector<fs::path> volumes(const fs::path& first) {
    if (volumeNumber(first) != 1) fail("unsupported");
    const auto base = first.parent_path() / first.stem();
    const auto width = first.extension().native().size() - 1;
    std::vector<fs::path> paths;
    for (std::size_t number = 1; number <= volumeLimit + 1; ++number) {
        auto digits = std::to_wstring(number);
        if (digits.size() < width) digits.insert(0, width - digits.size(), L'0');
        auto path = base;
        path += L"." + digits;
        if (attributes(path) == INVALID_FILE_ATTRIBUTES) {
            if (number == 1) fail("io");
            return paths;
        }
        if (number > volumeLimit) fail("limit");
        paths.push_back(std::move(path));
    }
    fail("limit");
}

LockedInput::LockedInput(const fs::path& input, const Options& options) : path(fullPath(input)), split(volumeNumber(path) != 0) {
    checkAncestors(path.parent_path());
    auto files = split ? volumes(path) : std::vector<fs::path>{path};
    for (const auto& file : files) {
        checkStop(options);
        WinHandle lock(CreateFileW(formats::longPath(file).c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
            OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
        if (!lock) fail("io");
        BY_HANDLE_FILE_INFORMATION info{};
        if (!GetFileInformationByHandle(lock.get(), &info)) fail("io");
        if (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) fail("link");
        if (info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_DEVICE)) fail("io");
        const auto bytes = (static_cast<std::uint64_t>(info.nFileSizeHigh) << 32) | info.nFileSizeLow;
        if (bytes > options.limits.maxInputBytes - size) fail("limit");
        size += bytes;
        locks.push_back(std::move(lock));
    }
}

Format inferFormat(const fs::path& path, Format requested) {
    if (requested != Format::Auto) return requested;
    const auto name = volumeNumber(path) ? path.stem() : path.filename();
    const auto ext = name.extension().native();
    constexpr std::pair<std::wstring_view, Format> types[] = {
        {L".zip", Format::Zip}, {L".7z", Format::SevenZip}, {L".tar", Format::Tar},
        {L".gz", Format::Gzip}, {L".tgz", Format::Gzip}, {L".bz2", Format::Bzip2}, {L".tbz", Format::Bzip2},
        {L".tbz2", Format::Bzip2}, {L".xz", Format::Xz}, {L".txz", Format::Xz}, {L".zst", Format::Zstd},
        {L".tzst", Format::Zstd}, {L".rar", Format::Rar}, {L".iso", Format::Iso}
    };
    for (const auto& [suffix, format] : types) {
        if (mt::equalsIgnoreCase(ext, suffix)) return format;
    }
    fail("unsupported");
}

}
