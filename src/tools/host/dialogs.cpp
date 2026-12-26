#include "dialogs.h"
#include "shared/strings.h"

#include <shlobj.h>
#include <shobjidl.h>
#include <wrl/client.h>

#include <cstring>
#include <memory>
#include <stdexcept>

namespace mt::tools {
namespace {

using Microsoft::WRL::ComPtr;
using Text = std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)>;

void check(HRESULT result) {
    if (FAILED(result)) throw std::runtime_error("IFileDialog (" + std::to_string(result) + ")");
}

void setTypes(IFileDialog& dialog, const Json& types) {
    std::vector<std::pair<std::wstring, std::wstring>> names;
    for (const auto& type : types.asArray()) {
        std::wstring patterns;
        for (const auto& item : type["patterns"].asArray()) patterns += (patterns.empty() ? L"" : L";") + utf8ToWide(item.asString()).value_or(L"");
        names.emplace_back(utf8ToWide(type["title"].asString()).value_or(L""), std::move(patterns));
    }
    if (names.empty()) return;
    std::vector<COMDLG_FILTERSPEC> specs;
    for (const auto& [title, patterns] : names) specs.push_back({title.c_str(), patterns.c_str()});
    check(dialog.SetFileTypes(static_cast<UINT>(specs.size()), specs.data()));
    const auto& first = names.front().second;
    if (const auto extension = first.substr(2, first.find(L';') - 2); extension.find(L'*') == extension.npos) check(dialog.SetDefaultExtension(extension.c_str()));
}

bool keepPrivate() {
    for (const auto* name : {L"ExcludeClipboardContentFromMonitorProcessing", L"CanIncludeInClipboardHistory", L"CanUploadToCloudClipboard"}) {
        const auto format = RegisterClipboardFormatW(name);
        const auto memory = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, sizeof(DWORD));
        if (format && memory && SetClipboardData(format, memory)) continue;
        if (memory) GlobalFree(memory);
        return false;
    }
    return true;
}

std::wstring pathOf(IShellItem& item) {
    PWSTR name = nullptr;
    if (FAILED(item.GetDisplayName(SIGDN_FILESYSPATH, &name))) return {};
    return Text(name, CoTaskMemFree).get();
}

}

std::vector<std::wstring> chooseFiles(HWND owner, const Json& options, bool save) {
    ComPtr<IFileDialog> dialog;
    check(CoCreateInstance(save ? CLSID_FileSaveDialog : CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog)));
    const bool folder = options["folder"].asBool(), many = options["many"].asBool();
    FILEOPENDIALOGOPTIONS flags{};
    check(dialog->GetOptions(&flags));
    flags |= FOS_FORCEFILESYSTEM | FOS_NOCHANGEDIR | (folder ? FOS_PICKFOLDERS : 0) | (many && !save ? FOS_ALLOWMULTISELECT : 0);
    check(dialog->SetOptions(flags));
    if (!folder) setTypes(*dialog.Get(), options["types"]);
    if (const auto name = utf8ToWide(options["name"].asString()); name && !name->empty()) check(dialog->SetFileName(name->c_str()));
    const auto shown = dialog->Show(owner);
    if (shown == HRESULT_FROM_WIN32(ERROR_CANCELLED)) return {};
    check(shown);
    std::vector<std::wstring> result;
    if (ComPtr<IFileOpenDialog> open; !save && SUCCEEDED(dialog.As(&open))) {
        ComPtr<IShellItemArray> items;
        DWORD count = 0;
        check(open->GetResults(&items));
        check(items->GetCount(&count));
        for (DWORD index = 0; index < count; ++index) {
            ComPtr<IShellItem> item;
            check(items->GetItemAt(index, &item));
            if (auto path = pathOf(*item.Get()); !path.empty()) result.push_back(std::move(path));
        }
        return result;
    }
    ComPtr<IShellItem> item;
    check(dialog->GetResult(&item));
    if (auto path = pathOf(*item.Get()); !path.empty()) result.push_back(std::move(path));
    return result;
}

bool showFile(const std::wstring& path) {
    PIDLIST_ABSOLUTE id = nullptr;
    if (FAILED(SHParseDisplayName(path.c_str(), nullptr, &id, 0, nullptr))) return false;
    const bool shown = SUCCEEDED(SHOpenFolderAndSelectItems(id, 0, nullptr, 0));
    ILFree(id);
    return shown;
}

bool copyText(HWND owner, std::string_view text, bool secret) {
    const auto value = utf8ToWide(text);
    if (!value) return false;
    const auto size = (value->size() + 1) * sizeof(wchar_t);
    const auto memory = GlobalAlloc(GMEM_MOVEABLE, size);
    if (!memory) return false;
    bool copied = false;
    if (auto* target = GlobalLock(memory)) {
        std::memcpy(target, value->c_str(), size);
        GlobalUnlock(memory);
        for (int attempt = 0; attempt < 10 && !copied; ++attempt) {
            if (attempt) Sleep(20);
            if (!OpenClipboard(owner)) continue;
            copied = EmptyClipboard() && (!secret || keepPrivate()) && SetClipboardData(CF_UNICODETEXT, memory);
            CloseClipboard();
        }
    }
    if (!copied) GlobalFree(memory);
    return copied;
}

}
