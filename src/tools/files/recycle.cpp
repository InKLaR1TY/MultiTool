#include "refusals.h"

#include <shellapi.h>
#include <sherrors.h>
#include <shlobj.h>
#include <wrl/client.h>

#include <atomic>

namespace mt::files {
namespace {

using Microsoft::WRL::ComPtr;

struct Batch {
    const web::Call& call;
    std::vector<HRESULT> results;
    std::vector<char> refused;
    Meter meter;
};

class Watcher : public IFileOperationProgressSink {
public:
    Watcher(Batch& batch, std::size_t index) : batch_(batch), index_(index) {}
    virtual ~Watcher() = default;

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** object) override {
        if (!object) return E_POINTER;
        if (id != __uuidof(IUnknown) && id != __uuidof(IFileOperationProgressSink)) return *object = nullptr, E_NOINTERFACE;
        *object = static_cast<IFileOperationProgressSink*>(this);
        AddRef();
        return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++references_; }
    ULONG STDMETHODCALLTYPE Release() override {
        const auto left = --references_;
        if (!left) delete this;
        return left;
    }
    HRESULT STDMETHODCALLTYPE StartOperations() override { return S_OK; }
    HRESULT STDMETHODCALLTYPE FinishOperations(HRESULT) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE PreRenameItem(DWORD, IShellItem*, LPCWSTR) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE PostRenameItem(DWORD, IShellItem*, LPCWSTR, HRESULT, IShellItem*) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE PreMoveItem(DWORD, IShellItem*, IShellItem*, LPCWSTR) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE PostMoveItem(DWORD, IShellItem*, IShellItem*, LPCWSTR, HRESULT, IShellItem*) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE PreCopyItem(DWORD, IShellItem*, IShellItem*, LPCWSTR) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE PostCopyItem(DWORD, IShellItem*, IShellItem*, LPCWSTR, HRESULT, IShellItem*) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE PreDeleteItem(DWORD flags, IShellItem*) override {
        if (batch_.call.stop.stop_requested()) return COPYENGINE_E_USER_CANCELLED;
        if (flags & TSF_DELETE_RECYCLE_IF_POSSIBLE) return S_OK;
        batch_.refused[index_] = 1;
        return E_ABORT;
    }
    HRESULT STDMETHODCALLTYPE PostDeleteItem(DWORD, IShellItem*, HRESULT result, IShellItem*) override {
        batch_.results[index_] = result;
        batch_.meter.add(1);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE PreNewItem(DWORD, IShellItem*, LPCWSTR) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE PostNewItem(DWORD, IShellItem*, LPCWSTR, LPCWSTR, DWORD, HRESULT, IShellItem*) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE UpdateProgress(UINT, UINT) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE ResetTimer() override { return S_OK; }
    HRESULT STDMETHODCALLTYPE PauseTimer() override { return S_OK; }
    HRESULT STDMETHODCALLTYPE ResumeTimer() override { return S_OK; }

private:
    std::atomic<ULONG> references_{1};
    Batch& batch_;
    std::size_t index_;
};

bool hasBin(const std::wstring& path) {
    if (networkPlace(path) || path.size() <= 3) return false;
    SHQUERYRBINFO info{sizeof(info)};
    return SUCCEEDED(SHQueryRecycleBinW(path.substr(0, 3).c_str(), &info));
}

std::wstring shortened(const std::wstring& path) {
    std::wstring text(32768, L'\0');
    const auto size = GetShortPathNameW(extended(path).c_str(), text.data(), static_cast<DWORD>(text.size()));
    if (!size || size >= text.size()) return path;
    text.resize(size);
    return text.starts_with(L"\\\\?\\") ? text.substr(4) : text;
}

std::wstring finalPath(const std::wstring& path) {
    const WinHandle file(CreateFileW(path.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
        FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_OPEN_NO_RECALL, nullptr));
    std::wstring full(32768, L'\0');
    const auto size = file ? GetFinalPathNameByHandleW(file.get(), full.data(), static_cast<DWORD>(full.size()), FILE_NAME_NORMALIZED) : 0;
    full.resize(size < full.size() ? size : 0);
    return full;
}

bool sameItem(const std::wstring& path, const std::wstring& seen) {
    const auto wanted = finalPath(extended(path));
    if (wanted.empty() || wanted != finalPath(seen)) return false;
    const WinHandle file(CreateFileW(seen.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
    const auto id = file ? identity(file.get()) : std::nullopt;
    return id && id == identity(path);
}

bool trimmedByShell(const std::wstring& path) {
    return (path + L"\\").find(L".\\") != path.npos || (path + L"\\").find(L" \\") != path.npos;
}

HRESULT shellItem(const std::wstring& path, IShellItem** item) {
    auto name = path;
    if (path.size() >= MAX_PATH || trimmedByShell(path)) name = shortened(path);
    if (!sameItem(path, name)) return HRESULT_FROM_WIN32(trimmedByShell(path) ? ERROR_BAD_PATHNAME : exists(path) && path.size() >= MAX_PATH ? ERROR_FILENAME_EXCED_RANGE : exists(path) ? ERROR_ACCESS_DENIED : ERROR_FILE_NOT_FOUND);
    ComPtr<IShellItem> made;
    if (const auto result = SHCreateItemFromParsingName(name.c_str(), nullptr, IID_PPV_ARGS(&made)); FAILED(result)) return result;
    PWSTR text = nullptr;
    if (const auto result = made->GetDisplayName(SIGDN_FILESYSPATH, &text); FAILED(result)) return result;
    const std::wstring seen = text;
    CoTaskMemFree(text);
    if (!sameItem(path, seen)) return HRESULT_FROM_WIN32(ERROR_BAD_PATHNAME);
    *item = made.Detach();
    return S_OK;
}

Json refusalOf(const std::wstring& path, DWORD code) { return code == ERROR_BAD_PATHNAME ? failureOf(path, web::ToolError("files.error.shell_name")) : failureOf(path, code); }

DWORD codeOf(HRESULT result) {
    if (HRESULT_FACILITY(result) == FACILITY_WIN32) return HRESULT_CODE(result);
    switch (result) {
    case COPYENGINE_E_USER_CANCELLED: return ERROR_CANCELLED;
    case COPYENGINE_E_ACCESS_DENIED_SRC: case COPYENGINE_E_REQUIRES_ELEVATION: return ERROR_ACCESS_DENIED;
    case COPYENGINE_E_SHARING_VIOLATION_SRC: return ERROR_SHARING_VIOLATION;
    case COPYENGINE_E_PATH_NOT_FOUND_SRC: return ERROR_PATH_NOT_FOUND;
    default: return static_cast<DWORD>(result);
    }
}

Json::Array toBin(const std::vector<std::wstring>& paths, const web::Call& call) {
    Json::Array failed;
    std::vector<std::size_t> waiting;
    Batch batch{call, std::vector<HRESULT>(paths.size(), E_PENDING), std::vector<char>(paths.size()), Meter(call, paths.size())};
    const auto noBin = [&](std::size_t index) { failed.push_back(failureOf(paths[index], web::ToolError("files.error.no_bin"))); };
    for (std::size_t i = 0; i < paths.size(); ++i) {
        if (!exists(paths[i])) failed.push_back(failureOf(paths[i], ERROR_FILE_NOT_FOUND));
        else if (hasBin(paths[i])) waiting.push_back(i);
        else noBin(i);
    }
    while (!waiting.empty()) {
        const auto before = waiting.size();
        ComPtr<IFileOperation> operation;
        auto result = CoCreateInstance(CLSID_FileOperation, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&operation));
        if (SUCCEEDED(result)) result = operation->SetOperationFlags(FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_SILENT | FOF_NOERRORUI | FOFX_RECYCLEONDELETE);
        if (FAILED(result)) throw web::ToolError("tools.error.failed", "IFileOperation");
        if (call.window) operation->SetOwnerWindow(call.window);
        std::vector<std::size_t> added;
        for (const auto index : waiting) {
            ComPtr<IShellItem> item;
            ComPtr<Watcher> watcher;
            watcher.Attach(new Watcher(batch, index));
            result = shellItem(paths[index], &item);
            if (SUCCEEDED(result)) result = operation->DeleteItem(item.Get(), watcher.Get());
            if (SUCCEEDED(result)) added.push_back(index);
            else failed.push_back(refusalOf(paths[index], codeOf(result)));
        }
        result = added.empty() ? S_OK : operation->PerformOperations();
        waiting.clear();
        for (const auto index : added) {
            if (batch.refused[index]) noBin(index);
            else if (!exists(paths[index])) continue;
            else if (call.stop.stop_requested()) failed.push_back(failureOf(paths[index], ERROR_CANCELLED));
            else if (batch.results[index] == E_PENDING) waiting.push_back(index);
            else failed.push_back(failureOf(paths[index], codeOf(FAILED(batch.results[index]) ? batch.results[index] : E_ABORT)));
        }
        if (waiting.size() == before) {
            for (const auto index : waiting) failed.push_back(failureOf(paths[index], codeOf(FAILED(result) ? result : E_ABORT)));
            break;
        }
    }
    return failed;
}

}

std::function<bool(const std::wstring&)>& recycleBinFor() {
    static std::function<bool(const std::wstring&)> current = hasBin;
    return current;
}

std::optional<std::wstring> shellPath(const std::wstring& path) {
    ComPtr<IShellItem> item;
    PWSTR text = nullptr;
    if (FAILED(shellItem(path, &item)) || FAILED(item->GetDisplayName(SIGDN_FILESYSPATH, &text))) return std::nullopt;
    std::wstring seen = text;
    CoTaskMemFree(text);
    return seen;
}

Recycler& recycler() {
    static Recycler current = toBin;
    return current;
}

Json::Array recycle(const std::vector<std::wstring>& paths, const web::Call& call) { return paths.empty() ? Json::Array{} : recycler()(paths, call); }

}
