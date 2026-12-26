#include "holders.h"

#include "processes/processes.h"

#include <psapi.h>
#include <winternl.h>

#include <algorithm>
#include <map>

namespace mt::files {
namespace {

constexpr std::size_t fewFiles = 64, batch = 500;
constexpr int mostQuestions = 200;
constexpr ULONGLONG directTime = 6000;
constexpr auto usingFile = static_cast<FILE_INFORMATION_CLASS>(47);
constexpr NTSTATUS tooSmall = static_cast<NTSTATUS>(0xC0000004L);

struct UsingFile {
    ULONG count;
    ULONG_PTR ids[1];
};

using Query = NTSTATUS(NTAPI*)(HANDLE, PIO_STATUS_BLOCK, PVOID, ULONG, FILE_INFORMATION_CLASS);

Query query() {
    static const auto found = reinterpret_cast<Query>(reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQueryInformationFile")));
    return directSearch() ? found : nullptr;
}

std::vector<DWORD> usersOf(const std::wstring& path, std::vector<ULONG_PTR>& buffer) {
    const auto ask = query();
    if (!ask) return {};
    const WinHandle file(CreateFileW(extended(path).c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
        FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_OPEN_NO_RECALL, nullptr));
    if (!file) return {};
    for (int attempt = 0; attempt < 6; ++attempt) {
        IO_STATUS_BLOCK state{};
        const auto status = ask(file.get(), &state, buffer.data(), static_cast<ULONG>(buffer.size() * sizeof(ULONG_PTR)), usingFile);
        if (status == tooSmall) {
            buffer.resize(buffer.size() * 4);
            continue;
        }
        if (status < 0) return {};
        const auto& found = *reinterpret_cast<const UsingFile*>(buffer.data());
        std::vector<DWORD> ids;
        for (ULONG i = 0; i < found.count; ++i) if (const auto id = static_cast<DWORD>(found.ids[i]); id != GetCurrentProcessId()) ids.push_back(id);
        return ids;
    }
    return {};
}

class Session {
public:
    Session() {
        wchar_t key[CCH_RM_SESSION_KEY + 1]{};
        if (const auto code = RmStartSession(&id_, 0, key)) throw web::ToolError("tools.error.failed", "RmStartSession " + std::to_string(code));
    }
    ~Session() { RmEndSession(id_); }
    Session(const Session&) = delete;
    Session& operator=(const Session&) = delete;

    std::vector<Holder> holders(const std::vector<std::wstring>& files) {
        std::vector<const wchar_t*> names;
        for (const auto& file : files) names.push_back(file.c_str());
        if (const auto code = RmRegisterResources(id_, static_cast<UINT>(names.size()), names.data(), 0, nullptr, 0, nullptr)) throw web::ToolError("tools.error.failed", "RmRegisterResources " + std::to_string(code));
        std::vector<RM_PROCESS_INFO> found(16);
        for (int attempt = 0; attempt < 8; ++attempt) {
            UINT needed = 0, count = static_cast<UINT>(found.size());
            DWORD reasons = 0;
            const auto code = RmGetList(id_, &needed, &count, found.data(), &reasons);
            if (code == ERROR_MORE_DATA) {
                found.resize(needed + 8);
                continue;
            }
            if (code) throw web::ToolError("tools.error.failed", "RmGetList " + std::to_string(code));
            found.resize(count);
            std::vector<Holder> list;
            for (const auto& item : found) {
                const auto& start = item.Process.ProcessStartTime;
                list.push_back({item.Process.dwProcessId, (static_cast<std::int64_t>(start.dwHighDateTime) << 32) | start.dwLowDateTime, item.strAppName, {}});
            }
            return list;
        }
        return {};
    }

private:
    DWORD id_ = 0;
};

struct Enough {};

}

bool& directSearch() {
    static bool allowed = true;
    return allowed;
}

std::vector<Holder> holdersOf(const std::vector<std::wstring>& files) { return files.empty() ? std::vector<Holder>{} : Session().holders(files); }

Places placesOf(const std::vector<std::wstring>& paths, std::size_t limit, Skipped& skipped, const web::Call& call) {
    Places places;
    const auto add = [&](std::vector<std::wstring>& list, std::wstring path) {
        if (places.size() >= limit) throw Enough{};
        list.push_back(std::move(path));
    };
    try {
        for (const auto& path : paths) {
            const auto entry = describe(path);
            if (!entry) skipped.add(path, "missing");
            else if (entry->link()) skipped.add(path, "link");
            else if (!entry->folder()) add(places.files, path);
            else {
                Walk options{.care = Care::Read};
                options.entering = [&](const std::wstring& folder) { add(places.folders, folder); };
                options.visit = [&](const std::wstring& folder, const std::vector<Entry>& entries) {
                    for (const auto& file : entries) if (!file.folder() && !file.link()) add(places.files, joined(folder, file.name));
                };
                walk(walkRoots({path}, Care::Read, skipped), options, skipped, call);
            }
        }
    } catch (const Enough&) {
        places.cut = true;
    }
    return places;
}

bool mapsFile(DWORD process, const std::wstring& path) {
    const WinHandle file(CreateFileW(extended(path).c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_OPEN_NO_RECALL, nullptr));
    std::wstring wanted(32768, L'\0'), name(32768, L'\0');
    const auto size = file ? GetFinalPathNameByHandleW(file.get(), wanted.data(), static_cast<DWORD>(wanted.size()), FILE_NAME_NORMALIZED | VOLUME_NAME_NT) : 0;
    const WinHandle target(OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ, FALSE, process));
    if (!size || size >= wanted.size() || !target) return true;
    wanted.resize(size);
    wanted = folded(wanted);
    MEMORY_BASIC_INFORMATION region{};
    const void* seen = nullptr;
    for (const BYTE* at = nullptr; VirtualQueryEx(target.get(), at, &region, sizeof(region)); at = static_cast<const BYTE*>(region.BaseAddress) + region.RegionSize) {
        if (region.State == MEM_FREE || region.Type == MEM_PRIVATE || region.AllocationBase == seen) continue;
        seen = region.AllocationBase;
        const auto length = K32GetMappedFileNameW(target.get(), region.BaseAddress, name.data(), static_cast<DWORD>(name.size()));
        if (length && folded(std::wstring_view(name).substr(0, length)) == wanted) return true;
    }
    return false;
}

Held heldBy(const Places& places, const web::Call& call) {
    Held held;
    std::map<std::pair<DWORD, std::int64_t>, Holder> all;
    const auto add = [&](const Holder& holder, const std::vector<std::wstring>& files) {
        auto& found = all.try_emplace({holder.id, holder.started}, holder).first->second;
        for (const auto& file : files) if (std::ranges::find(found.files, file) == found.files.end()) found.files.push_back(file);
    };
    std::vector<std::wstring> usual, closely;
    for (const auto& file : places.files) {
        if (file.size() < MAX_PATH) usual.push_back(file);
        if (file.size() >= MAX_PATH || places.files.size() <= fewFiles) closely.push_back(file);
    }
    Meter meter(call, usual.size() + closely.size() + places.folders.size());
    int asked = 0;
    const std::function<void(std::vector<std::wstring>)> split = [&](std::vector<std::wstring> files) {
        web::stopIfAsked(call);
        ++asked;
        const auto holders = holdersOf(files);
        if (files.size() == 1 || holders.empty() || asked > mostQuestions) {
            for (const auto& holder : holders) add(holder, files.size() == 1 ? files : std::vector<std::wstring>{});
            meter.add(files.size());
            return;
        }
        const auto middle = files.begin() + static_cast<std::ptrdiff_t>(files.size() / 2);
        split({files.begin(), middle});
        split({middle, files.end()});
    };
    for (std::size_t at = 0; at < usual.size(); at += batch)
        split({usual.begin() + static_cast<std::ptrdiff_t>(at), usual.begin() + static_cast<std::ptrdiff_t>(std::min(at + batch, usual.size()))});

    std::map<DWORD, std::vector<std::wstring>> direct;
    std::vector<ULONG_PTR> buffer(512);
    const auto moment = nowTicks();
    const auto end = GetTickCount64() + directTime;
    const auto ask = [&](const std::vector<std::wstring>& list) {
        for (const auto& path : list) {
            web::stopIfAsked(call);
            if (GetTickCount64() > end) {
                held.partial = true;
                return;
            }
            meter.at(path);
            for (const auto id : usersOf(path, buffer)) direct[id].push_back(path);
            meter.add(1);
        }
    };
    if (query()) {
        ask(closely);
        ask(places.folders);
    }
    const auto running = processes::snapshot();
    for (const auto& [id, files] : direct) {
        const auto process = running.find(id);
        if (process != running.end() && process->second.created <= moment) add({id, process->second.created, process->second.name, {}}, files);
    }
    for (auto& [key, holder] : all) held.holders.push_back(std::move(holder));
    return held;
}

}
