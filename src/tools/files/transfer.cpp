#include "common.h"

#include "shared/strings.h"
#include "shared/temp_marker.h"

#include <algorithm>

namespace mt::files {
namespace {

constexpr DWORD carried = FILE_ATTRIBUTE_READONLY | FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM | FILE_ATTRIBUTE_ARCHIVE | FILE_ATTRIBUTE_NOT_CONTENT_INDEXED;

DWORD CALLBACK progress(LARGE_INTEGER, LARGE_INTEGER, LARGE_INTEGER, LARGE_INTEGER, DWORD, DWORD, HANDLE, HANDLE, void* call) {
    return static_cast<const web::Call*>(call)->stop.stop_requested() ? PROGRESS_CANCEL : PROGRESS_CONTINUE;
}

std::vector<std::wstring> streamsOf(const std::wstring& path) {
    std::vector<std::wstring> names;
    WIN32_FIND_STREAM_DATA data{};
    const auto search = FindFirstStreamW(extended(path).c_str(), FindStreamInfoStandard, &data, 0);
    if (search == INVALID_HANDLE_VALUE) return names;
    do if (std::wstring_view(data.cStreamName) != L"::$DATA") names.emplace_back(data.cStreamName);
    while (FindNextStreamW(search, &data));
    FindClose(search);
    return names;
}

bool keepsStreams(const std::wstring& folder) {
    if (pretended().plain) return false;
    const WinHandle place(CreateFileW(extended(joined(folder, L"")).c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr));
    DWORD flags = 0;
    return place && GetVolumeInformationByHandleW(place.get(), nullptr, 0, nullptr, nullptr, &flags, nullptr, 0) && (flags & FILE_NAMED_STREAMS);
}

std::pair<std::uint64_t, std::string> digest(HANDLE file, const std::wstring& path, const web::Call& call) {
    std::vector<std::uint8_t> buffer(1 << 20);
    Hasher hasher("sha256");
    std::uint64_t size = 0;
    if (!SetFilePointerEx(file, {}, nullptr, FILE_BEGIN)) fail(GetLastError(), path);
    while (const auto count = readSome(file, buffer, path)) {
        web::stopIfAsked(call);
        hasher.add({buffer.data(), count});
        size += count;
    }
    return {size, hasher.finish()};
}

void erase(const std::wstring& path) {
    SetFileAttributesW(extended(path).c_str(), FILE_ATTRIBUTE_NORMAL);
    DeleteFileW(extended(path).c_str());
}

DWORD removeOpened(HANDLE file) {
    FILE_DISPOSITION_INFO_EX exact{FILE_DISPOSITION_FLAG_DELETE | FILE_DISPOSITION_FLAG_POSIX_SEMANTICS | FILE_DISPOSITION_FLAG_IGNORE_READONLY_ATTRIBUTE};
    if (SetFileInformationByHandle(file, FileDispositionInfoEx, &exact, sizeof(exact))) return ERROR_SUCCESS;
    if (const auto code = GetLastError(); code != ERROR_INVALID_PARAMETER && code != ERROR_INVALID_FUNCTION && code != ERROR_NOT_SUPPORTED) return code;
    FILE_BASIC_INFO before{};
    GetFileInformationByHandleEx(file, FileBasicInfo, &before, sizeof(before));
    if (before.FileAttributes & FILE_ATTRIBUTE_READONLY) {
        FILE_BASIC_INFO open{};
        open.FileAttributes = FILE_ATTRIBUTE_NORMAL;
        SetFileInformationByHandle(file, FileBasicInfo, &open, sizeof(open));
    }
    FILE_DISPOSITION_INFO plain{TRUE};
    if (SetFileInformationByHandle(file, FileDispositionInfo, &plain, sizeof(plain))) return ERROR_SUCCESS;
    const auto code = GetLastError();
    SetFileInformationByHandle(file, FileBasicInfo, &before, sizeof(before));
    return code;
}

struct Pending {
    std::wstring path;
    TempMarker marker;
    explicit Pending(std::wstring name) : path(std::move(name)), marker(path) {}
    ~Pending() {
        if (!path.empty()) erase(path);
        marker.release();
    }
};

}

Volumes& pretended() {
    static Volumes current;
    return current;
}

void transfer(const std::wstring& from, const std::wstring& to, const web::Call& call, bool remove) {
    web::stopIfAsked(call);
    const auto entry = describe(from);
    if (!entry) fail(ERROR_FILE_NOT_FOUND, from);
    if (entry->folder() || entry->link()) throw web::ToolError("files.error.not_file");
    if (const auto code = presence(to); code == ERROR_SUCCESS) fail(ERROR_ALREADY_EXISTS, to);
    WinHandle source(CreateFileW(extended(from).c_str(), GENERIC_READ | (remove ? DELETE | FILE_WRITE_ATTRIBUTES : 0), FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr));
    if (!source) fail(GetLastError(), from);
    FILE_BASIC_INFO basic{};
    if (!GetFileInformationByHandleEx(source.get(), FileBasicInfo, &basic, sizeof(basic))) fail(GetLastError(), from);
    const auto streams = streamsOf(from);
    const bool named = keepsStreams(folderOf(to));
    if (!named && std::ranges::any_of(streams, [](const auto& name) { return !equalsIgnoreCase(name, L":Zone.Identifier:$DATA"); })) throw web::ToolError("files.error.streams");
    needSpace(folderOf(to), sizeOf(source.get(), from));

    Pending pending(joined(folderOf(to), L".mt-" + wide(randomName()) + L".tmp"));
    if (!CopyFileExW(extended(from).c_str(), extended(pending.path).c_str(), progress, const_cast<web::Call*>(&call), nullptr, COPY_FILE_FAIL_IF_EXISTS)) fail(GetLastError(), from);
    SetFileAttributesW(extended(pending.path).c_str(), FILE_ATTRIBUTE_NORMAL);
    {
        const WinHandle copy(CreateFileW(extended(pending.path).c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr));
        if (!copy || !FlushFileBuffers(copy.get())) fail(GetLastError(), to);
        if (digest(source.get(), from, call) != digest(copy.get(), to, call)) throw web::ToolError("files.error.copy", narrow(nameOf(from)));
        if (named) for (const auto& name : streams) {
            const auto one = openForReading(from + name), two = openForReading(pending.path + name);
            if (digest(one.get(), from, call) != digest(two.get(), to, call)) throw web::ToolError("files.error.copy", narrow(nameOf(from)));
        }
        auto same = basic;
        same.ChangeTime.QuadPart = 0;
        same.FileAttributes = basic.FileAttributes & carried;
        if (!same.FileAttributes) same.FileAttributes = FILE_ATTRIBUTE_NORMAL;
        if (!SetFileInformationByHandle(copy.get(), FileBasicInfo, &same, sizeof(same))) fail(GetLastError(), to);
    }
    web::stopIfAsked(call);
    if (!MoveFileExW(extended(pending.path).c_str(), extended(to).c_str(), MOVEFILE_WRITE_THROUGH)) fail(GetLastError(), to);
    pending.path.clear();
    if (!remove) return;
    if (const auto code = removeOpened(source.get())) {
        erase(to);
        fail(code, from);
    }
}

}
