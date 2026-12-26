#include "detail.h"

#include "formats/io.h"

#include <objbase.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstring>
#include <format>
#include <numeric>
#include <vector>

namespace mt::pdf::detail {

bool interrupted(const Control& control) noexcept {
    return control.stop.stop_requested() || std::chrono::steady_clock::now() >= control.deadline;
}

void check(const Control& control) {
    if (control.stop.stop_requested()) fail("error.pdf.cancelled");
    if (std::chrono::steady_clock::now() >= control.deadline) fail("error.pdf.timeout");
}

void report(const Control& control, std::string_view stage, std::size_t done, std::size_t total) {
    check(control);
    if (control.progress) control.progress({stage, total ? static_cast<double>(done) / static_cast<double>(total) : 1.0});
    check(control);
}

Path fullPath(const Path& path) {
    require(!path.empty(), "error.pdf.path");
    const auto& name = path.native();
    if (name.starts_with(L"\\\\?\\UNC\\")) return fullPath(L"\\\\" + name.substr(8));
    if (name.starts_with(L"\\\\?\\") && name.size() >= 7 && name[5] == L':' && name[6] == L'\\' &&
        ((name[4] >= L'A' && name[4] <= L'Z') || (name[4] >= L'a' && name[4] <= L'z'))) return fullPath(name.substr(4));
    require(name.find_first_of(L"\r\n") == std::wstring::npos &&
        name.find(L'\0') == std::wstring::npos &&
        !name.starts_with(L"\\\\.\\") && !name.starts_with(L"\\\\?\\") &&
        path.relative_path().native().find(L':') == std::wstring::npos, "error.pdf.path");
    return formats::longPath(path);
}

std::string utf8(std::wstring_view value) {
    if (value.empty()) return {};
    const int size = static_cast<int>(value.size());
    const int bytes = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, value.data(), size, nullptr, 0, nullptr, nullptr);
    require(bytes > 0, "error.pdf.encoding");
    std::string result(static_cast<std::size_t>(bytes), '\0');
    require(WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, value.data(), size, result.data(), bytes, nullptr, nullptr) == bytes,
        "error.pdf.encoding");
    return result;
}

std::wstring wide(std::string_view value) {
    if (value.empty()) return {};
    require(value.size() <= (1u << 20) && value.find('\0') == std::string_view::npos, "error.pdf.encoding");
    const int size = static_cast<int>(value.size());
    const int units = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.data(), size, nullptr, 0);
    require(units > 0, "error.pdf.encoding");
    std::wstring result(static_cast<std::size_t>(units), L'\0');
    require(MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.data(), size, result.data(), units) == units,
        "error.pdf.encoding");
    return result;
}

std::uint64_t fileSize(HANDLE file) {
    LARGE_INTEGER size{};
    require(GetFileSizeEx(file, &size) && size.QuadPart >= 0, "error.pdf.read");
    return static_cast<std::uint64_t>(size.QuadPart);
}

WinHandle openInput(const Path& path, std::uint64_t limit) {
    const auto full = fullPath(path);
    WinHandle file(CreateFileW(full.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
        FILE_FLAG_RANDOM_ACCESS, nullptr));
    require(file && GetFileType(file.get()) == FILE_TYPE_DISK, "error.pdf.open");
    const auto size = fileSize(file.get());
    require(size != 0, "error.pdf.empty");
    require(size <= limit, "error.pdf.limit");
    return file;
}

void copyInput(HANDLE source, const Path& target, const Control& control) {
    WinHandle output(CreateFileW(target.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr));
    require(static_cast<bool>(output), "error.pdf.write");
    std::vector<char> buffer(1u << 20);
    require(SetFilePointerEx(source, {}, nullptr, FILE_BEGIN), "error.pdf.read");
    const auto total = static_cast<std::size_t>(fileSize(source));
    std::size_t copied = 0;
    while (copied < total) {
        check(control);
        DWORD read = 0;
        DWORD written = 0;
        const auto needed = static_cast<DWORD>(std::min(buffer.size(), total - copied));
        require(ReadFile(source, buffer.data(), needed, &read, nullptr) && read == needed, "error.pdf.read");
        require(WriteFile(output.get(), buffer.data(), read, &written, nullptr) && written == read, "error.pdf.write");
        copied += read;
        report(control, "notice.pdf.copying", copied, total);
    }
}

void appendCodePoint(std::string& output, unsigned ch) {
    if (ch <= 0x7f) output += static_cast<char>(ch);
    else if (ch <= 0x7ff) {
        output += static_cast<char>(0xc0u | (ch >> 6));
        output += static_cast<char>(0x80u | (ch & 0x3fu));
    } else if (ch <= 0x10ffff && !(ch >= 0xd800 && ch <= 0xdfff)) {
        if (ch > 0xffff) output += static_cast<char>(0xf0u | (ch >> 18));
        output += static_cast<char>((ch > 0xffff ? 0x80u : 0xe0u) | ((ch >> 12) & (ch > 0xffff ? 0x3fu : 0xfu)));
        output += static_cast<char>(0x80u | ((ch >> 6) & 0x3fu));
        output += static_cast<char>(0x80u | (ch & 0x3fu));
    } else output += "\xef\xbf\xbd";
}

std::vector<int> selectPages(int count, std::span<const Range> ranges) {
    require(ranges.size() <= maxPages, "error.pdf.limit");
    if (ranges.empty()) {
        std::vector<int> all(static_cast<std::size_t>(count));
        std::iota(all.begin(), all.end(), 0);
        return all;
    }
    std::vector<int> marks(static_cast<std::size_t>(count) + 1);
    for (const auto& range : ranges) {
        require(range.first >= 1 && range.first <= range.last && range.last <= count, "error.pdf.range");
        ++marks[static_cast<std::size_t>(range.first - 1)];
        --marks[static_cast<std::size_t>(range.last)];
    }
    std::vector<int> pages;
    int active = 0;
    for (int index = 0; index < count; ++index) {
        active += marks[static_cast<std::size_t>(index)];
        if (active > 0) pages.push_back(index);
    }
    return pages;
}

void validateSize(const PageSize& size) {
    require(size.width >= 0.01 && size.height >= 0.01 && size.width <= maxPoints && size.height <= maxPoints,
        "error.pdf.page_size");
}

void validateRaster(int width, int height) {
    require(width > 0 && height > 0 && width <= maxSide && height <= maxSide &&
        static_cast<std::uint64_t>(width) * static_cast<std::uint64_t>(height) <= maxPixels, "error.pdf.raster_limit");
}

Path numbered(std::wstring_view prefix, int index, std::wstring_view extension) {
    return std::format(L"{}-{:05}{}", prefix, index, extension);
}

Outputs::Outputs(const Path& directory) : directory_(fullPath(directory.empty() ? Path(L".") : directory)) {
    GUID id{};
    wchar_t name[40]{};
    require(SUCCEEDED(CoCreateGuid(&id)) && StringFromGUID2(id, name, static_cast<int>(std::size(name))) > 0, "error.pdf.write");
    staging_ = directory_ / (std::wstring(L".mt-pdf-") + name);
    require(CreateDirectoryW(staging_.c_str(), nullptr), "error.pdf.write");
    marker_ = TempMarker(staging_);
}

Outputs::~Outputs() {
    for (const auto& entry : entries_) DeleteFileW(entry.temporary.c_str());
    if (RemoveDirectoryW(staging_.c_str())) marker_.release();
}

Path Outputs::add(const Path& filename) {
    require(entries_.size() < maxFiles, "error.pdf.limit");
    require(!filename.empty() && filename == filename.filename() && filename != L"." && filename != L".." &&
        filename.native().find_first_of(L":\r\n") == std::wstring::npos &&
        filename.native().find(L'\0') == std::wstring::npos, "error.pdf.path");
    const auto target = directory_ / filename;
    require(GetFileAttributesW(target.c_str()) == INVALID_FILE_ATTRIBUTES, "error.pdf.exists");
    auto temporary = staging_ / numbered(L"part", static_cast<int>(entries_.size()), L".tmp");
    entries_.push_back({temporary, target});
    return temporary;
}

void Outputs::account(const Path& file) {
    const auto handle = openInput(file, maxOutput);
    const auto bytes = fileSize(handle.get());
    require(bytes <= maxOutput - bytes_, "error.pdf.limit");
    bytes_ += bytes;
}

namespace {

void renameFile(HANDLE handle, const Path& path) {
    const auto bytes = path.native().size() * sizeof(wchar_t);
    const auto size = offsetof(FILE_RENAME_INFO, FileName) + bytes + sizeof(wchar_t);
    std::vector<std::max_align_t> storage((size + sizeof(std::max_align_t) - 1) / sizeof(std::max_align_t));
    auto* info = reinterpret_cast<FILE_RENAME_INFO*>(storage.data());
    info->ReplaceIfExists = FALSE;
    info->RootDirectory = nullptr;
    info->FileNameLength = static_cast<DWORD>(bytes);
    std::memcpy(info->FileName, path.c_str(), bytes + sizeof(wchar_t));
    if (SetFileInformationByHandle(handle, FileRenameInfo, info, static_cast<DWORD>(size))) return;
    const auto error = GetLastError();
    if (error == ERROR_ALREADY_EXISTS || error == ERROR_FILE_EXISTS || GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES)
        fail("error.pdf.exists");
    fail("error.pdf.write");
}

Path displayPath(const Path& path) {
    if (path.native().starts_with(L"\\\\?\\UNC\\")) return L"\\\\" + path.native().substr(8);
    if (path.native().size() < MAX_PATH && path.native().starts_with(L"\\\\?\\")) return path.native().substr(4);
    return path;
}

}

Paths Outputs::commit(const Control& control) {
    std::vector<WinHandle> handles;
    Paths outputs;
    handles.reserve(entries_.size());
    outputs.reserve(entries_.size());
    std::uint64_t total = 0;
    for (const auto& entry : entries_) {
        check(control);
        require(GetFileAttributesW(entry.target.c_str()) == INVALID_FILE_ATTRIBUTES, "error.pdf.exists");
        WinHandle handle(CreateFileW(entry.temporary.c_str(), GENERIC_READ | GENERIC_WRITE | DELETE, FILE_SHARE_READ, nullptr,
            OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
        require(static_cast<bool>(handle), "error.pdf.write");
        FILE_ATTRIBUTE_TAG_INFO attributes{};
        require(GetFileInformationByHandleEx(handle.get(), FileAttributeTagInfo, &attributes, sizeof(attributes)) &&
            !(attributes.FileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)), "error.pdf.write");
        const auto bytes = fileSize(handle.get());
        require(bytes > 0 && bytes <= maxOutput - total, "error.pdf.limit");
        total += bytes;
        require(FlushFileBuffers(handle.get()), "error.pdf.write");
        outputs.push_back(displayPath(entry.target));
        handles.push_back(std::move(handle));
    }
    std::size_t published = 0;
    try {
        for (; published < handles.size(); ++published) {
            check(control);
            renameFile(handles[published].get(), entries_[published].target);
        }
    } catch (...) {
        FILE_DISPOSITION_INFO remove{TRUE};
        for (std::size_t index = 0; index < published; ++index)
            SetFileInformationByHandle(handles[index].get(), FileDispositionInfo, &remove, sizeof(remove));
        throw;
    }
    return outputs;
}

}
