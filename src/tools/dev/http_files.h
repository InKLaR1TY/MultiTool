#pragma once

#include <windows.h>

#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace mt::dev {

struct FileHandle {
    HANDLE value = INVALID_HANDLE_VALUE;
    FileHandle() = default;
    explicit FileHandle(HANDLE handle) : value(handle) {}
    FileHandle(FileHandle&& other) noexcept : value(std::exchange(other.value, INVALID_HANDLE_VALUE)) {}
    FileHandle& operator=(FileHandle&& other) noexcept { std::swap(value, other.value); return *this; }
    ~FileHandle() { if (*this) CloseHandle(value); }
    explicit operator bool() const { return value != INVALID_HANDLE_VALUE; }
};

struct HttpRequest {
    std::string method, target;
    int minor = 1;
    std::map<std::string, std::string, std::less<>> headers;
    std::string_view header(std::string_view name) const;
};

struct ByteRange {
    std::uint64_t first = 0, last = 0;
};

enum class RangeKind { Whole, Part, Wrong };

struct Entry {
    std::wstring name;
    bool folder = false;
    std::uint64_t size = 0, modified = 0;
};

std::optional<HttpRequest> readRequest(std::string_view head);
std::optional<std::vector<std::wstring>> pathParts(std::string_view target);
bool servableName(std::wstring_view name);
RangeKind readRange(std::string_view header, std::uint64_t size, ByteRange& range);
std::string_view mimeType(const std::filesystem::path& file);
std::string encodePath(std::string_view text);
std::string httpDate(std::uint64_t fileTime);
bool allowedHost(std::string_view host, bool lan, std::string_view computer);
std::string listingPage(std::string_view path, std::vector<Entry> entries, bool root);

class Root {
public:
    explicit Root(const std::filesystem::path& folder);
    FileHandle open(const std::vector<std::wstring>& parts, BY_HANDLE_FILE_INFORMATION& info) const;
    static std::vector<Entry> list(const FileHandle& folder, std::size_t limit);

private:
    std::wstring final_;
};

}
