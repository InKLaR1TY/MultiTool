#pragma once

#include "shared/win_handle.h"
#include "web/module.h"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace mt::files {

inline constexpr std::size_t maxItems = 200000;

std::wstring wide(const std::string& text);
std::string narrow(std::wstring_view text);
std::wstring pathFrom(const Json& value);
std::vector<std::wstring> pathsFrom(const Json& list);
std::wstring extended(std::wstring_view path);
std::wstring folderOf(std::wstring_view path);
std::wstring nameOf(std::wstring_view path);
std::wstring joined(std::wstring_view folder, std::wstring_view name);
std::wstring folded(std::wstring_view text);
bool inside(std::wstring_view path, std::wstring_view folder);

std::string errorKey(DWORD code);
[[noreturn]] void fail(DWORD code, std::wstring_view path = {});
Json failureOf(std::wstring_view path, DWORD code);
Json failureOf(std::wstring_view path, const web::ToolError& error);

std::int64_t milliseconds(std::int64_t ticks);
std::int64_t ticksFrom(std::int64_t milliseconds);
std::int64_t nowTicks();

struct Entry {
    std::wstring name;
    DWORD attributes = 0, tag = 0;
    std::uint64_t size = 0, allocated = 0;
    std::int64_t created = 0, modified = 0, accessed = 0;

    bool folder() const { return attributes & FILE_ATTRIBUTE_DIRECTORY; }
    bool hidden() const { return attributes & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM); }
    bool link() const;
    bool cloud() const;
};

std::optional<Entry> describe(const std::wstring& path);
bool exists(const std::wstring& path);
DWORD presence(const std::wstring& path);
std::optional<std::string> identity(HANDLE file, bool brief = false);
std::optional<std::string> identity(const std::wstring& path);
std::wstring realPath(const std::wstring& path);
DWORD listFolder(const std::wstring& path, std::vector<Entry>& entries);

enum class Care { Read, Change };
bool networkPlace(const std::wstring& path);
bool systemPlace(const std::wstring& path, Care care);
bool systemText(const std::wstring& path, Care care);
bool foreignData(const std::wstring& path, const std::wstring& root);
std::vector<std::wstring>& knownFolders();
void refuseSystemPlace(const std::wstring& path);

class Skipped {
public:
    void add(std::wstring_view path, std::string_view reason);
    Json json() const;
    std::size_t total() const { return total_; }

private:
    Json::Array items_;
    std::size_t total_ = 0;
};

struct Walk {
    Care care = Care::Read;
    int depth = 1000;
    std::function<void(const std::wstring& folder, const std::vector<Entry>& entries)> visit;
    std::function<void(const std::wstring& folder)> entering;
};
std::vector<std::wstring> walkRoots(const std::vector<std::wstring>& folders, Care care, Skipped& skipped);
void walk(const std::vector<std::wstring>& roots, const Walk& options, Skipped& skipped, const web::Call& call);

struct Item {
    std::wstring path;
    Entry entry;
};
std::vector<Item> collect(const Json& input, Skipped& skipped, const web::Call& call);
Json itemJson(const Item& item);
Json listItems(const Json& input, web::Call& call);

class Meter {
public:
    Meter(const web::Call& call, std::uint64_t total) : call_(call), total_(total) {}
    void add(std::uint64_t amount);
    void at(std::wstring_view path) { path_ = path; }

private:
    const web::Call& call_;
    std::uint64_t total_, done_ = 0;
    ULONGLONG shown_ = 0;
    std::wstring path_;
};

WinHandle openForReading(const std::wstring& path);
std::size_t readSome(HANDLE file, std::span<std::uint8_t> buffer, const std::wstring& path);
std::uint64_t sizeOf(HANDLE file, const std::wstring& path);
std::int64_t difference(const std::wstring& left, const std::wstring& right, Meter& meter, const web::Call& call);
void needSpace(const std::wstring& folder, std::uint64_t bytes);

class SafeOutput {
public:
    explicit SafeOutput(std::wstring target);
    ~SafeOutput();
    SafeOutput(const SafeOutput&) = delete;
    SafeOutput& operator=(const SafeOutput&) = delete;

    void write(std::span<const std::uint8_t> bytes);
    void close();
    void commit();
    void withdraw();
    const std::wstring& target() const { return target_; }
    const std::wstring& temporary() const { return temporary_; }

private:
    struct Marker;
    std::wstring target_, temporary_;
    std::unique_ptr<Marker> marker_;
    WinHandle file_;
    bool committed_ = false;
};

std::string randomName();
std::string hex(std::span<const std::uint8_t> bytes);

class Hasher {
public:
    explicit Hasher(std::string_view algorithm);
    ~Hasher();
    Hasher(const Hasher&) = delete;
    Hasher& operator=(const Hasher&) = delete;
    void add(std::span<const std::uint8_t> bytes);
    std::string finish();

private:
    void* hash_ = nullptr;
    std::size_t size_ = 0;
};

using Recycler = std::function<Json::Array(const std::vector<std::wstring>& paths, const web::Call& call)>;
Recycler& recycler();
std::optional<std::wstring> shellPath(const std::wstring& path);
Json::Array recycle(const std::vector<std::wstring>& paths, const web::Call& call);

std::string shotDate(const std::wstring& path);

class Journal {
public:
    explicit Journal(std::string_view tool);
    void step(const Json& step);
    void moved(const Json& facts);
    void dropLast();
    std::string finish(std::size_t items = 0);
    std::size_t steps() const { return steps_; }

private:
    void line(const Json& value);
    std::filesystem::path file_;
    std::string id_;
    WinHandle handle_;
    std::size_t steps_ = 0;
};

DWORD moveItem(const std::wstring& from, const std::wstring& to, Journal& journal, const web::Call* acrossDisks = nullptr);
FILETIME filetime(std::int64_t ticks);
struct Volumes {
    bool other = false, plain = false;
};
Volumes& pretended();
void transfer(const std::wstring& from, const std::wstring& to, const web::Call& call, bool remove);
void makeFolders(const std::wstring& folder, Journal& journal);
Json lastJournal(std::string_view tool);
Json undoJournal(std::string_view tool, const std::string& id, const web::Call& call);
void addUndo(web::Module& module, const std::string& tool);
void addSave(web::Module& module, const std::string& tool);

}
