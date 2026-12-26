#include "io.h"

#include "detail.h"
#include "shared/strings.h"
#include "shared/win_handle.h"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cstring>

namespace mt::formats {

namespace {

constexpr std::size_t maxTransfer = 1u << 30;

std::string describe(const std::filesystem::path& path, DWORD code) {
    return wideToUtf8(path.native()).value_or("?") + " (" + std::to_string(code) + ")";
}

[[noreturn]] void failWindows(std::string_view key, const std::filesystem::path& path, DWORD code = GetLastError()) {
    if (code == ERROR_DISK_FULL || code == ERROR_HANDLE_DISK_FULL) key = "file.disk_full";
    detail::fail(key, describe(path, code));
}

bool nameTaken(DWORD code) {
    return code == ERROR_FILE_EXISTS || code == ERROR_ALREADY_EXISTS;
}

void writeAll(HANDLE file, const std::filesystem::path& path, ByteView bytes, std::optional<std::uint64_t> offset) {
    while (!bytes.empty()) {
        OVERLAPPED position{};
        if (offset) {
            position.Offset = static_cast<DWORD>(*offset);
            position.OffsetHigh = static_cast<DWORD>(*offset >> 32);
        }
        DWORD written = 0;
        const DWORD count = static_cast<DWORD>(std::min(bytes.size(), maxTransfer));
        if (!WriteFile(file, bytes.data(), count, &written, offset ? &position : nullptr) || !written) {
            failWindows("file.write", path);
        }
        bytes = bytes.subspan(written);
        if (offset) *offset += written;
    }
}

std::wstring_view namePrefix(std::wstring_view name, std::size_t limit) {
    if (name.size() <= limit) return name;
    if (limit && name[limit - 1] >= 0xD800 && name[limit - 1] <= 0xDBFF) --limit;
    return name.substr(0, limit);
}

std::wstring numberedName(std::wstring_view stem, std::wstring_view extension, int number, std::size_t limit) {
    const std::wstring suffix = L" (" + std::to_wstring(number) + L")";
    extension = namePrefix(extension, limit - suffix.size() - 1);
    stem = namePrefix(stem, limit - suffix.size() - extension.size());
    std::wstring name(stem);
    name += suffix;
    name += extension;
    return name;
}

}

ByteView asBytes(std::string_view text) {
    return {reinterpret_cast<const std::uint8_t*>(text.data()), text.size()};
}

std::string_view asText(ByteView bytes) {
    return {reinterpret_cast<const char*>(bytes.data()), bytes.size()};
}

std::filesystem::path longPath(const std::filesystem::path& path) {
    if (path.native().starts_with(L"\\\\?\\") || path.native().starts_with(L"\\\\.\\")) return path;
    const DWORD needed = GetFullPathNameW(path.c_str(), 0, nullptr, nullptr);
    if (!needed) return path;
    std::wstring full(needed, L'\0');
    const DWORD count = GetFullPathNameW(path.c_str(), needed, full.data(), nullptr);
    if (!count || count >= needed) return path;
    full.resize(count);
    if (full.starts_with(L"\\\\.\\") || full.starts_with(L"\\\\?\\")) return full;
    if (full.starts_with(L"\\\\")) return L"\\\\?\\UNC\\" + full.substr(2);
    return L"\\\\?\\" + full;
}

Result<std::size_t> MemorySource::read(std::span<std::uint8_t> buffer) {
    const std::size_t count = std::min(buffer.size(), rest_.size());
    if (count) std::memcpy(buffer.data(), rest_.data(), count);
    rest_ = rest_.subspan(count);
    return count;
}

Status MemoryFile::readAt(std::uint64_t offset, std::span<std::uint8_t> buffer) {
    return detail::guarded([&] {
        if (offset > bytes_.size() || buffer.size() > bytes_.size() - offset) detail::fail("truncated");
        if (!buffer.empty()) std::memcpy(buffer.data(), bytes_.data() + offset, buffer.size());
    });
}

Status MemorySink::write(ByteView bytes) {
    return detail::guarded([&] {
        if (bytes.size() > maxBytes_ - bytes_.size()) detail::fail("too_large", std::to_string(maxBytes_));
        bytes_.insert(bytes_.end(), bytes.begin(), bytes.end());
    });
}

Status MemorySink::patch(std::uint64_t offset, ByteView bytes) {
    return detail::guarded([&] {
        if (offset > bytes_.size() || bytes.size() > bytes_.size() - offset) detail::fail("file.write", "patch");
        std::copy(bytes.begin(), bytes.end(), bytes_.begin() + static_cast<std::ptrdiff_t>(offset));
    });
}

struct InputFile::State {
    WinHandle file;
    std::filesystem::path path;
    std::uint64_t size = 0;
    std::uint64_t position = 0;
};

InputFile::InputFile(std::unique_ptr<State> state) : state_(std::move(state)) {}
InputFile::~InputFile() = default;

Result<std::unique_ptr<InputFile>> InputFile::open(const std::filesystem::path& path) {
    return detail::guarded([&] {
        auto state = std::make_unique<State>();
        state->path = path;
        state->file = WinHandle(CreateFileW(longPath(path).c_str(), GENERIC_READ,
            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
        LARGE_INTEGER size{};
        if (!state->file || !GetFileSizeEx(state->file.get(), &size)) failWindows("file.open", path);
        state->size = static_cast<std::uint64_t>(size.QuadPart);
        return std::unique_ptr<InputFile>(new InputFile(std::move(state)));
    });
}

std::uint64_t InputFile::size() const {
    return state_->size;
}

Result<std::int64_t> InputFile::modifiedUnix() const {
    return detail::guarded([&]() -> std::int64_t {
        FILETIME time{};
        if (!GetFileTime(state_->file.get(), nullptr, nullptr, &time)) failWindows("file.time", state_->path);
        const std::uint64_t ticks = static_cast<std::uint64_t>(time.dwHighDateTime) << 32 | time.dwLowDateTime;
        return static_cast<std::int64_t>(ticks / 10000000) - 11644473600;
    });
}

Result<std::size_t> InputFile::read(std::span<std::uint8_t> buffer) {
    return detail::guarded([&]() -> std::size_t {
        const std::uint64_t left = state_->size - state_->position;
        const std::size_t count = static_cast<std::size_t>(std::min<std::uint64_t>(std::min(buffer.size(), maxTransfer), left));
        if (!count) return 0;
        detail::need(readAt(state_->position, buffer.first(count)));
        state_->position += count;
        return count;
    });
}

Status InputFile::readAt(std::uint64_t offset, std::span<std::uint8_t> buffer) {
    return detail::guarded([&] {
        if (offset > state_->size || buffer.size() > state_->size - offset) detail::fail("truncated");
        while (!buffer.empty()) {
            OVERLAPPED position{};
            position.Offset = static_cast<DWORD>(offset);
            position.OffsetHigh = static_cast<DWORD>(offset >> 32);
            DWORD count = 0;
            const DWORD wanted = static_cast<DWORD>(std::min(buffer.size(), maxTransfer));
            if (!ReadFile(state_->file.get(), buffer.data(), wanted, &count, &position) || !count) {
                failWindows("file.read", state_->path);
            }
            buffer = buffer.subspan(count);
            offset += count;
        }
    });
}

struct OutputFile::State {
    WinHandle file;
    std::filesystem::path target;
    std::filesystem::path temporary;
    Bytes pending;
    std::uint64_t written = 0;
    std::optional<Error> writeError;
    bool committed = false;

    template<class Function>
    Status writeOperation(Function&& work) {
        if (writeError) return *writeError;
        Status result = detail::guarded(std::forward<Function>(work));
        if (!result) writeError = result.error();
        return result;
    }

    void flush() {
        writeAll(file.get(), target, pending, written);
        written += pending.size();
        pending.clear();
    }

    ~State() {
        if (!file) return;
        file.reset();
        if (!committed) DeleteFileW(temporary.c_str());
    }
};

OutputFile::OutputFile(std::unique_ptr<State> state) : state_(std::move(state)) {}
OutputFile::~OutputFile() = default;

Result<std::unique_ptr<OutputFile>> OutputFile::create(const std::filesystem::path& target) {
    return detail::guarded([&] {
        static std::atomic<unsigned> counter = 0;
        auto state = std::make_unique<State>();
        state->target = longPath(target);
        if (state->target.filename().empty()) detail::fail("file.create", describe(target, ERROR_INVALID_NAME));
        for (int attempt = 0; attempt < 100; ++attempt) {
            const std::wstring name = L"~mt" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64())
                + L"-" + std::to_wstring(++counter) + L".tmp";
            state->temporary = state->target.parent_path() / name;
            state->file = WinHandle(CreateFileW(state->temporary.c_str(), GENERIC_READ | GENERIC_WRITE | DELETE, 0, nullptr,
                CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr));
            if (state->file) return std::unique_ptr<OutputFile>(new OutputFile(std::move(state)));
            if (!nameTaken(GetLastError())) break;
        }
        failWindows("file.create", target);
    });
}

Status OutputFile::write(ByteView bytes) {
    return state_->writeOperation([&] {
        constexpr std::size_t bufferSize = 1u << 18;
        if (!state_->file) detail::fail("file.write", "closed");
        if (bytes.size() > bufferSize - state_->pending.size()) state_->flush();
        if (bytes.size() >= bufferSize) {
            writeAll(state_->file.get(), state_->target, bytes, state_->written);
            state_->written += bytes.size();
        } else {
            state_->pending.insert(state_->pending.end(), bytes.begin(), bytes.end());
        }
    });
}

Status OutputFile::patch(std::uint64_t offset, ByteView bytes) {
    return state_->writeOperation([&] {
        const std::uint64_t total = state_->written + state_->pending.size();
        if (!state_->file || offset > total || bytes.size() > total - offset) detail::fail("file.write", "patch");
        if (offset + bytes.size() > state_->written) {
            if (offset >= state_->written) {
                std::copy(bytes.begin(), bytes.end(),
                    state_->pending.begin() + static_cast<std::ptrdiff_t>(offset - state_->written));
                return;
            }
            state_->flush();
        }
        writeAll(state_->file.get(), state_->target, bytes, offset);
    });
}

Status OutputFile::setModifiedTime(std::int64_t unixSeconds) {
    return detail::guarded([&] {
        constexpr std::int64_t epochSeconds = 11644473600;
        constexpr std::int64_t maxSeconds = 900000000000;
        if (unixSeconds < -epochSeconds || unixSeconds > maxSeconds) detail::fail("file.time");
        detail::need(state_->writeOperation([&] { state_->flush(); }));
        const auto ticks = static_cast<std::uint64_t>(unixSeconds + epochSeconds) * 10000000;
        const FILETIME time{static_cast<DWORD>(ticks), static_cast<DWORD>(ticks >> 32)};
        if (!SetFileTime(state_->file.get(), nullptr, nullptr, &time)) failWindows("file.time", state_->target);
    });
}

Result<std::filesystem::path> OutputFile::commit() {
    return detail::guarded([&] {
        detail::need(state_->writeOperation([&] {
            if (!state_->file || state_->committed) detail::fail("file.write", "closed");
            state_->flush();
        }));
        const std::wstring stem = state_->target.stem().native();
        const std::wstring extension = state_->target.extension().native();
        DWORD maxComponent = 255;
        DWORD volumeComponent = 0;
        if (GetVolumeInformationByHandleW(state_->file.get(), nullptr, 0, nullptr, &volumeComponent, nullptr, nullptr, 0)
            && volumeComponent >= 12) maxComponent = volumeComponent;
        for (int number = 1; number < 100000; ++number) {
            const std::filesystem::path name = number == 1
                ? state_->target
                : state_->target.parent_path() / numberedName(stem, extension, number, maxComponent);
            const std::wstring& text = name.native();
            Bytes buffer(sizeof(FILE_RENAME_INFO) + text.size() * sizeof(wchar_t));
            auto* info = reinterpret_cast<FILE_RENAME_INFO*>(buffer.data());
            info->ReplaceIfExists = FALSE;
            info->FileNameLength = static_cast<DWORD>(text.size() * sizeof(wchar_t));
            std::memcpy(info->FileName, text.data(), info->FileNameLength);
            if (SetFileInformationByHandle(state_->file.get(), FileRenameInfo, info, static_cast<DWORD>(buffer.size()))) {
                state_->committed = true;
                state_->file.reset();
                const std::wstring_view plain = text;
                if (plain.starts_with(L"\\\\?\\UNC\\")) return std::filesystem::path(L"\\\\" + text.substr(8));
                if (plain.starts_with(L"\\\\?\\")) return std::filesystem::path(text.substr(4));
                return name;
            }
            const DWORD code = GetLastError();
            const bool occupied = nameTaken(code)
                || (code == ERROR_ACCESS_DENIED && GetFileAttributesW(name.c_str()) != INVALID_FILE_ATTRIBUTES);
            if (!occupied) failWindows("file.write", state_->target, code);
        }
        detail::fail("file.write", describe(state_->target, ERROR_FILE_EXISTS));
    });
}

Result<std::uint64_t> copyAll(ByteSource& source, ByteSink& sink, std::stop_token stop,
    const std::function<void(std::uint64_t)>& progress) {
    return detail::guarded([&] {
        Bytes buffer(1u << 17);
        std::uint64_t total = 0;
        while (true) {
            detail::checkStop(stop);
            const std::size_t count = detail::need(source.read(buffer));
            if (!count) return total;
            detail::need(sink.write(ByteView(buffer).first(count)));
            total += count;
            if (progress) progress(total);
        }
    });
}

Result<Bytes> readAll(ByteSource& source, std::uint64_t maxBytes) {
    return detail::guarded([&] {
        Bytes bytes;
        std::size_t used = 0;
        while (true) {
            if (bytes.size() - used < 4096) bytes.resize(std::max<std::size_t>(65536, bytes.size() * 2));
            const std::size_t count = detail::need(source.read(std::span(bytes).subspan(used)));
            if (!count) break;
            used += count;
            if (used > maxBytes) detail::fail("too_large", std::to_string(maxBytes));
        }
        bytes.resize(used);
        return bytes;
    });
}

Result<Bytes> readFileBytes(const std::filesystem::path& path, std::uint64_t maxBytes) {
    return detail::guarded([&] {
        const auto file = detail::need(InputFile::open(path));
        if (file->size() > maxBytes) detail::fail("too_large", std::to_string(maxBytes));
        Bytes bytes(static_cast<std::size_t>(file->size()));
        detail::need(file->readAt(0, bytes));
        return bytes;
    });
}

}
