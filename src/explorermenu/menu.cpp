#include "shellmenu/modern.h"

#include <shlwapi.h>
#include <shobjidl.h>
#include <wrl/client.h>
#include <wrl/implements.h>
#pragma warning(push)
#pragma warning(disable: 4324)
#include <wrl/module.h>
#pragma warning(pop)

#include <memory>
#include <optional>

namespace {

using namespace Microsoft::WRL;

struct Item {
    std::wstring id, title;
};

struct Menu {
    std::wstring program, title;
    std::vector<Item> items;
};

std::wstring read(const wchar_t* name, DWORD type) {
    constexpr auto key = L"Software\\MultiTool\\ExplorerMenu";
    DWORD size = 0;
    if (RegGetValueW(HKEY_CURRENT_USER, key, name, type, nullptr, nullptr, &size) != ERROR_SUCCESS || size > 65536) return {};
    std::wstring value(size / sizeof(wchar_t) + 1, L'\0');
    if (RegGetValueW(HKEY_CURRENT_USER, key, name, type, nullptr, value.data(), &size) != ERROR_SUCCESS) return {};
    value.resize(size / sizeof(wchar_t));
    while (!value.empty() && !value.back()) value.pop_back();
    return value;
}

std::shared_ptr<const Menu> load() {
    auto menu = std::make_shared<Menu>();
    menu->program = read(L"Program", RRF_RT_REG_SZ);
    menu->title = read(L"Title", RRF_RT_REG_SZ);
    const auto items = read(L"Items", RRF_RT_REG_MULTI_SZ);
    for (std::size_t from = 0; from < items.size();) {
        const auto to = std::min(items.find(L'\0', from), items.size());
        const auto line = items.substr(from, to - from);
        if (const auto tab = line.find(L'\t'); tab != line.npos) menu->items.push_back({line.substr(0, tab), line.substr(tab + 1)});
        from = to + 1;
    }
    if (menu->program.empty() || GetFileAttributesW(menu->program.c_str()) == INVALID_FILE_ATTRIBUTES) menu->items.clear();
    return menu;
}

std::wstring paths(IShellItemArray* items) {
    std::wstring result;
    DWORD count = 0;
    if (!items || FAILED(items->GetCount(&count))) return result;
    for (DWORD i = 0; i < count; ++i) {
        ComPtr<IShellItem> item;
        PWSTR path = nullptr;
        if (FAILED(items->GetItemAt(i, &item)) || FAILED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) continue;
        result.append(path).push_back(L'\0');
        CoTaskMemFree(path);
    }
    return result;
}

HRESULT start(const std::wstring& program, const std::wstring& id, const std::wstring& files) {
    if (files.empty()) return S_OK;
    SECURITY_ATTRIBUTES inherited{sizeof(inherited), nullptr, TRUE};
    HANDLE input = nullptr, output = nullptr;
    if (!CreatePipe(&input, &output, &inherited, 65536)) return HRESULT_FROM_WIN32(GetLastError());
    SetHandleInformation(output, HANDLE_FLAG_INHERIT, 0);
    SIZE_T size = 0;
    InitializeProcThreadAttributeList(nullptr, 2, 0, &size);
    const auto storage = std::make_unique<std::byte[]>(size);
    const auto attributes = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage.get());
    DWORD policy = PROCESS_CREATION_DESKTOP_APP_BREAKAWAY_ENABLE_PROCESS_TREE;
    STARTUPINFOEXW info{};
    info.StartupInfo.cb = sizeof(info);
    info.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    info.StartupInfo.hStdInput = input;
    info.lpAttributeList = attributes;
    PROCESS_INFORMATION process{};
    auto command = L"\"" + program + L"\" --files " + id;
    const auto folder = program.substr(0, program.find_last_of(L"\\/"));
    HRESULT result = S_OK;
    if (!InitializeProcThreadAttributeList(attributes, 2, 0, &size)) result = HRESULT_FROM_WIN32(GetLastError());
    else {
        const bool ready = UpdateProcThreadAttribute(attributes, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, &input, sizeof(input), nullptr, nullptr) &&
            UpdateProcThreadAttribute(attributes, 0, PROC_THREAD_ATTRIBUTE_DESKTOP_APP_POLICY, &policy, sizeof(policy), nullptr, nullptr);
        if (!ready || !CreateProcessW(program.c_str(), command.data(), nullptr, nullptr, TRUE, EXTENDED_STARTUPINFO_PRESENT, nullptr, folder.c_str(),
            &info.StartupInfo, &process)) result = HRESULT_FROM_WIN32(GetLastError());
        DeleteProcThreadAttributeList(attributes);
    }
    CloseHandle(input);
    if (SUCCEEDED(result)) {
        AllowSetForegroundWindow(process.dwProcessId);
        auto data = reinterpret_cast<const char*>(files.data());
        auto left = static_cast<DWORD>(files.size() * sizeof(wchar_t));
        for (DWORD written = 0; left && WriteFile(output, data, left, &written, nullptr); left -= written, data += written) {}
        CloseHandle(process.hThread);
        CloseHandle(process.hProcess);
    }
    CloseHandle(output);
    return result;
}

class Command : public RuntimeClass<RuntimeClassFlags<ClassicCom>, IExplorerCommand> {
public:
    explicit Command(std::shared_ptr<const Menu> menu = {}, std::optional<std::size_t> item = {}) : menu_(menu ? std::move(menu) : load()), item_(item) {}

    IFACEMETHODIMP GetTitle(IShellItemArray*, PWSTR* title) override { return SHStrDupW((item_ ? menu_->items[*item_].title : menu_->title).c_str(), title); }
    IFACEMETHODIMP GetIcon(IShellItemArray*, PWSTR* icon) override {
        *icon = nullptr;
        return item_ ? E_NOTIMPL : SHStrDupW((menu_->program + L",0").c_str(), icon);
    }
    IFACEMETHODIMP GetToolTip(IShellItemArray*, PWSTR* text) override {
        *text = nullptr;
        return E_NOTIMPL;
    }
    IFACEMETHODIMP GetCanonicalName(GUID* name) override {
        *name = GUID_NULL;
        return S_OK;
    }
    IFACEMETHODIMP GetState(IShellItemArray*, BOOL, EXPCMDSTATE* state) override {
        *state = menu_->items.empty() ? ECS_HIDDEN : ECS_ENABLED;
        return S_OK;
    }
    IFACEMETHODIMP GetFlags(EXPCMDFLAGS* flags) override {
        *flags = item_ ? ECF_DEFAULT : ECF_HASSUBCOMMANDS;
        return S_OK;
    }
    IFACEMETHODIMP Invoke(IShellItemArray* items, IBindCtx*) override {
        try { return item_ ? start(menu_->program, menu_->items[*item_].id, paths(items)) : S_OK; }
        catch (...) { return E_FAIL; }
    }
    IFACEMETHODIMP EnumSubCommands(IEnumExplorerCommand** commands) override;

private:
    std::shared_ptr<const Menu> menu_;
    std::optional<std::size_t> item_;
};

class Commands : public RuntimeClass<RuntimeClassFlags<ClassicCom>, IEnumExplorerCommand> {
public:
    explicit Commands(std::shared_ptr<const Menu> menu) : menu_(std::move(menu)) {}

    IFACEMETHODIMP Next(ULONG count, IExplorerCommand** commands, ULONG* fetched) override {
        ULONG made = 0;
        for (; made < count && next_ < menu_->items.size(); ++made) {
            auto command = Make<Command>(menu_, next_++);
            if (!command) return E_OUTOFMEMORY;
            commands[made] = command.Detach();
        }
        if (fetched) *fetched = made;
        return made == count ? S_OK : S_FALSE;
    }
    IFACEMETHODIMP Skip(ULONG count) override {
        next_ = std::min(menu_->items.size(), next_ + count);
        return S_OK;
    }
    IFACEMETHODIMP Reset() override {
        next_ = 0;
        return S_OK;
    }
    IFACEMETHODIMP Clone(IEnumExplorerCommand** copy) override {
        *copy = nullptr;
        return E_NOTIMPL;
    }

private:
    std::shared_ptr<const Menu> menu_;
    std::size_t next_ = 0;
};

HRESULT Command::EnumSubCommands(IEnumExplorerCommand** commands) {
    *commands = nullptr;
    if (item_) return E_NOTIMPL;
    const auto list = Make<Commands>(menu_);
    return list ? list.CopyTo(commands) : E_OUTOFMEMORY;
}

class Factory : public RuntimeClass<RuntimeClassFlags<ClassicCom>, IClassFactory> {
public:
    IFACEMETHODIMP CreateInstance(IUnknown* outer, REFIID id, void** object) override {
        *object = nullptr;
        if (outer) return CLASS_E_NOAGGREGATION;
        try {
            const auto command = Make<Command>();
            return command ? command.CopyTo(id, object) : E_OUTOFMEMORY;
        } catch (...) {
            return E_FAIL;
        }
    }
    IFACEMETHODIMP LockServer(BOOL lock) override {
        lock ? Module<InProc>::GetModule().IncrementObjectCount() : Module<InProc>::GetModule().DecrementObjectCount();
        return S_OK;
    }
};

}

STDAPI DllGetClassObject(REFCLSID clsid, REFIID id, void** object) {
    *object = nullptr;
    CLSID own{};
    if (FAILED(CLSIDFromString((std::wstring(L"{") + mt::modernMenuClass + L"}").c_str(), &own)) || clsid != own) return CLASS_E_CLASSNOTAVAILABLE;
    const auto factory = Make<Factory>();
    return factory ? factory.CopyTo(id, object) : E_OUTOFMEMORY;
}

STDAPI DllCanUnloadNow() { return Module<InProc>::GetModule().Terminate() ? S_OK : S_FALSE; }

BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, void*) {
    if (reason == DLL_PROCESS_ATTACH) DisableThreadLibraryCalls(instance);
    return TRUE;
}
