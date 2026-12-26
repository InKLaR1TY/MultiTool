#include "watch.h"

#include "shared/win_handle.h"

#include <dbt.h>

#include <algorithm>
#include <atomic>
#include <mutex>
#include <thread>

namespace mt::core {
namespace {

constexpr DWORD retryInterval = 300000;
constexpr DWORD bufferSize = 65536;

std::uint64_t ticks(FILETIME time) {
    return (static_cast<std::uint64_t>(time.dwHighDateTime) << 32) | time.dwLowDateTime;
}

struct FindHandle {
    HANDLE value;
    ~FindHandle() { if (value != INVALID_HANDLE_VALUE) FindClose(value); }
};

struct Watch {
    FolderSpec spec;
    WinHandle handle;
    OVERLAPPED io{};
    std::byte* buffer = nullptr;
    FILETIME since{};
    bool unavailable = false;
    bool opened = false;
    HDEVNOTIFY ejection = nullptr;
    bool pending = false;
};

bool read(Watch& watch) {
    watch.io = {};
    watch.pending = ReadDirectoryChangesW(watch.handle.get(), watch.buffer, bufferSize,
        watch.spec.subfolders, FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_DIR_NAME,
        nullptr, &watch.io, nullptr) != FALSE;
    return watch.pending;
}

}

void listTriggerFolder(const FolderSpec& folder, const std::function<void(const WIN32_FIND_DATAW&, const std::filesystem::path&)>& visit) {
    std::vector<std::filesystem::path> pending{folder.path};
    while (!pending.empty()) {
        auto path = std::move(pending.back());
        pending.pop_back();
        WIN32_FIND_DATAW data{};
        const FindHandle find{FindFirstFileW((path / L"*").c_str(), &data)};
        if (find.value == INVALID_HANDLE_VALUE) continue;
        do {
            const std::wstring_view name(data.cFileName);
            if (name == L"." || name == L".." || (data.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) continue;
            if (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
                if (folder.subfolders) pending.push_back(path / name);
            } else visit(data, path / name);
        } while (FindNextFileW(find.value, &data));
    }
}

struct FolderWatch::State {
    State(std::vector<FolderSpec> folders, std::function<void()> signal, HWND target) : wake(std::move(signal)), window(target),
        port(CreateIoCompletionPort(INVALID_HANDLE_VALUE, nullptr, 0, 1)),
        buffers(std::make_unique_for_overwrite<std::byte[]>(folders.size() * bufferSize)) {
        watches.reserve(folders.size());
        for (std::size_t i = 0; i < folders.size(); ++i)
            watches.push_back({std::move(folders[i]), {}, {}, buffers.get() + i * bufferSize});
        thread = std::thread([this] { run(); });
    }

    ~State() {
        if (port) PostQueuedCompletionStatus(port.get(), 0, 0, nullptr);
        thread.join();
    }

    void publish(std::vector<FolderEvent> events) {
        if (events.empty()) return;
        bool signal;
        {
            const std::lock_guard lock(mutex);
            signal = queue.empty();
            queue.insert(queue.end(), std::make_move_iterator(events.begin()), std::make_move_iterator(events.end()));
        }
        if (signal) wake();
    }

    void close(Watch& watch) {
        if (watch.ejection) UnregisterDeviceNotification(std::exchange(watch.ejection, nullptr));
        watch.handle.reset();
    }

    void lost(Watch& watch) {
        close(watch);
        if (watch.unavailable) return;
        watch.unavailable = true;
        publish({{watch.spec.id, {}, FolderChange::Unavailable}});
    }

    void open(Watch& watch) {
        if (watch.handle || watch.pending) return;
        GetSystemTimePreciseAsFileTime(&watch.since);
        watch.handle.reset(CreateFileW(watch.spec.path.c_str(), FILE_LIST_DIRECTORY,
            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
            FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OVERLAPPED, nullptr));
        if (!watch.handle ||
            !CreateIoCompletionPort(watch.handle.get(), port.get(), reinterpret_cast<ULONG_PTR>(&watch), 0) || !read(watch)) {
            lost(watch);
            return;
        }
        if (watch.unavailable || !watch.opened) publish({{watch.spec.id, {}, FolderChange::Available}});
        watch.unavailable = false;
        watch.opened = true;
        if (window) {
            DEV_BROADCAST_HANDLE filter{};
            filter.dbch_size = sizeof(filter);
            filter.dbch_devicetype = DBT_DEVTYP_HANDLE;
            filter.dbch_handle = watch.handle.get();
            watch.ejection = RegisterDeviceNotificationW(window, &filter, DEVICE_NOTIFY_WINDOW_HANDLE);
        }
    }

    void collect(const Watch& watch, DWORD bytes) {
        std::vector<FolderEvent> events;
        if (!bytes) {
            listTriggerFolder(watch.spec, [&](const auto& data, const auto& path) {
                if (ticks(data.ftCreationTime) >= ticks(watch.since)) events.push_back({watch.spec.id, path, FolderChange::Added});
            });
        } else {
            DWORD pos = 0;
            while (pos < bytes) {
                const auto& info = *reinterpret_cast<const FILE_NOTIFY_INFORMATION*>(watch.buffer + pos);
                const std::wstring_view name(info.FileName, info.FileNameLength / sizeof(wchar_t));
                const auto change = info.Action == FILE_ACTION_REMOVED || info.Action == FILE_ACTION_RENAMED_OLD_NAME
                    ? FolderChange::Removed : FolderChange::Added;
                events.push_back({watch.spec.id, watch.spec.path / name, change});
                if (!info.NextEntryOffset) break;
                pos += info.NextEntryOffset;
            }
        }
        publish(std::move(events));
    }

    void run() {
        if (!port) {
            for (auto& watch : watches) lost(watch);
            return;
        }
        for (auto& watch : watches) open(watch);
        std::size_t draining = 0;
        bool stopping = false;
        auto nextRetry = GetTickCount64() + retryInterval;
        for (;;) {
            const auto now = GetTickCount64();
            if (!stopping && now >= nextRetry) {
                for (auto& watch : watches) open(watch);
                nextRetry = now + retryInterval;
            }
            DWORD bytes = 0;
            ULONG_PTR key = 0;
            OVERLAPPED* io = nullptr;
            const auto delay = now >= nextRetry ? retryInterval : static_cast<DWORD>(nextRetry - now);
            const BOOL ok = GetQueuedCompletionStatus(port.get(), &bytes, &key, &io, stopping ? INFINITE : delay);
            const DWORD error = ok ? ERROR_SUCCESS : GetLastError();
            if (stopping) {
                if (io && --draining == 0) break;
            } else if (io) {
                auto& watch = *reinterpret_cast<Watch*>(key);
                watch.pending = false;
                if (ok || error == ERROR_NOTIFY_ENUM_DIR) {
                    if (ok && bytes) {
                        collect(watch, bytes);
                        if (!read(watch)) lost(watch);
                    } else if (read(watch)) collect(watch, 0);
                    else lost(watch);
                } else lost(watch);
            } else if (ok && key == 2) {
                for (auto& watch : watches) if (watch.ejection && watch.ejection == ejecting.load()) lost(watch);
                SetEvent(released.get());
            } else if (ok && key == 1) {
                for (auto& watch : watches) open(watch);
            } else if (ok) {
                stopping = true;
                for (auto& watch : watches) if (watch.pending) {
                    ++draining;
                    if (watch.handle) CancelIoEx(watch.handle.get(), &watch.io);
                    close(watch);
                } else close(watch);
                if (!draining) break;
            }
        }
    }

    std::function<void()> wake;
    HWND window;
    WinHandle released{CreateEventW(nullptr, FALSE, FALSE, nullptr)};
    std::atomic<HDEVNOTIFY> ejecting = nullptr;
    WinHandle port;
    std::unique_ptr<std::byte[]> buffers;
    std::vector<Watch> watches;
    std::mutex mutex;
    std::vector<FolderEvent> queue;
    std::thread thread;
};

FolderWatch::FolderWatch(std::vector<FolderSpec> folders, std::function<void()> wake, HWND window)
    : state_(std::make_unique<State>(std::move(folders), std::move(wake), window)) {}

FolderWatch::~FolderWatch() = default;

bool FolderWatch::matches(const std::vector<FolderSpec>& folders) const {
    return std::ranges::equal(state_->watches, folders, {}, &Watch::spec);
}

void FolderWatch::retry() {
    if (state_->port) PostQueuedCompletionStatus(state_->port.get(), 0, 1, nullptr);
}

void FolderWatch::release(HDEVNOTIFY ejection) {
    if (!state_->port || !state_->released) return;
    state_->ejecting = ejection;
    if (PostQueuedCompletionStatus(state_->port.get(), 0, 2, nullptr)) WaitForSingleObject(state_->released.get(), 2000);
}

std::vector<FolderEvent> FolderWatch::take() {
    const std::lock_guard lock(state_->mutex);
    return std::exchange(state_->queue, {});
}

}
