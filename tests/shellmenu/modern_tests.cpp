#include "modern.h"
#include "registry_root.h"
#include "shared/paths.h"
#include "shared/strings.h"
#include "test.h"

#include <AppxPackaging.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <shobjidl.h>
#include <wrl/client.h>

using namespace mt;
using Microsoft::WRL::ComPtr;

namespace {

struct Apartment {
    Apartment() { MT_CHECK(SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))); }
    ~Apartment() { CoUninitialize(); }
};

struct OtherUser {
    explicit OtherUser(HKEY root) { MT_EQ(RegOverridePredefKey(HKEY_CURRENT_USER, root), ERROR_SUCCESS); }
    ~OtherUser() { RegOverridePredefKey(HKEY_CURRENT_USER, nullptr); }
};

struct TestFolder {
    std::filesystem::path path = std::filesystem::temp_directory_path() / (L"mt-modern-" + std::to_wstring(GetCurrentProcessId()));
    TestFolder() { std::filesystem::create_directories(path); }
    ~TestFolder() {
        std::error_code ignored;
        std::filesystem::remove_all(path, ignored);
    }
};

std::wstring title(IExplorerCommand* command) {
    PWSTR text = nullptr;
    MT_EQ(command->GetTitle(nullptr, &text), S_OK);
    std::wstring result = text;
    CoTaskMemFree(text);
    return result;
}

struct Library {
    HMODULE module = LoadLibraryW((executableDir() / L"modules" / L"mt-menu.dll").c_str());
    ~Library() { FreeLibrary(module); }
    ComPtr<IExplorerCommand> command() const {
        const auto entry = reinterpret_cast<HRESULT(STDAPICALLTYPE*)(REFCLSID, REFIID, void**)>(reinterpret_cast<void*>(GetProcAddress(module, "DllGetClassObject")));
        MT_CHECK(entry != nullptr);
        CLSID clsid{};
        CLSIDFromString((std::wstring(L"{") + modernMenuClass + L"}").c_str(), &clsid);
        ComPtr<IClassFactory> factory;
        ComPtr<IExplorerCommand> made;
        MT_EQ(entry(clsid, IID_PPV_ARGS(&factory)), S_OK);
        MT_EQ(factory->CreateInstance(nullptr, IID_PPV_ARGS(&made)), S_OK);
        return made;
    }
};

}

MT_TEST(modern_menu_shows_items_and_passes_files) {
    const Apartment apartment;
    const TestFolder folder;
    RegistryRoot root;
    HKEY software = nullptr;
    MT_EQ(RegCreateKeyExW(root.key, L"Software", 0, nullptr, 0, KEY_ALL_ACCESS, nullptr, &software, nullptr), ERROR_SUCCESS);
    const auto program = executableDir() / L"mt_test_shell_worker.exe";
    MT_EQ(writeModernItems(software, program, "ru"), ERROR_SUCCESS);
    const auto first = folder.path / L"Отчёт за май.txt", second = folder.path / L"b & c.txt", target = folder.path / L"got";
    MT_CHECK(writeFileAtomic(first, "1") && writeFileAtomic(second, "2"));
    {
        const OtherUser user(root.key);
        const Library library;
        const auto menu = library.command();
        MT_CHECK(title(menu.Get()) == L"MultiTool");
        EXPCMDSTATE state = ECS_HIDDEN;
        MT_CHECK(menu->GetState(nullptr, FALSE, &state) == S_OK && state == ECS_ENABLED);
        ComPtr<IEnumExplorerCommand> list;
        MT_EQ(menu->EnumSubCommands(&list), S_OK);
        std::vector<ComPtr<IExplorerCommand>> items;
        for (ComPtr<IExplorerCommand> item; list->Next(1, item.ReleaseAndGetAddressOf(), nullptr) == S_OK;) items.push_back(item);
        MT_EQ(items.size(), 10U);
        MT_CHECK(title(items[0].Get()) == L"Все действия" && title(items[1].Get()) == L"Конвертировать: PNG");
        PIDLIST_ABSOLUTE ids[2]{ILCreateFromPathW(first.c_str()), ILCreateFromPathW(second.c_str())};
        ComPtr<IShellItemArray> chosen;
        MT_EQ(SHCreateShellItemArrayFromIDLists(2, const_cast<PCIDLIST_ABSOLUTE*>(ids), &chosen), S_OK);
        for (const auto id : ids) ILFree(id);
        SetEnvironmentVariableW(L"MT_STUB_FILES", target.c_str());
        MT_EQ(items[1]->Invoke(chosen.Get(), nullptr), S_OK);
        SetEnvironmentVariableW(L"MT_STUB_FILES", nullptr);
        std::optional<std::string> got;
        for (int i = 0; i < 200 && !(got = readFile(target)); ++i) Sleep(25);
        MT_CHECK(got.has_value());
        const std::wstring text(reinterpret_cast<const wchar_t*>(got->data()), got->size() / sizeof(wchar_t));
        MT_CHECK(text == L"--files 01.png" + std::wstring(1, L'\0') + first.native() + L'\0' + second.native() + L'\0');
        MT_EQ(removeModernItems(software), ERROR_SUCCESS);
        MT_CHECK(library.command()->GetState(nullptr, FALSE, &state) == S_OK && state == ECS_HIDDEN);
    }
    RegCloseKey(software);
}

MT_TEST(modern_package_is_complete) {
    const Apartment apartment;
    const TestFolder folder;
    const auto file = folder.path / L"menu.msix";
    const std::string logo = "\x89PNG\r\n\x1a\n";
    MT_EQ(buildModernPackage(file, executableDir() / L"modules" / L"mt-menu.dll", executableDir() / L"mt-shell.exe", "1.2.3", std::as_bytes(std::span(logo))), S_OK);
    ComPtr<IAppxFactory> factory;
    ComPtr<IStream> stream;
    ComPtr<IAppxPackageReader> reader;
    MT_EQ(CoCreateInstance(__uuidof(AppxFactory), nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory)), S_OK);
    MT_EQ(SHCreateStreamOnFileEx(file.c_str(), STGM_READ, 0, FALSE, nullptr, &stream), S_OK);
    MT_EQ(factory->CreatePackageReader(stream.Get(), &reader), S_OK);
    for (const auto* name : {L"mt-menu.dll", L"mt-shell.exe", L"logo.png"}) {
        ComPtr<IAppxFile> part;
        MT_EQ(reader->GetPayloadFile(name, &part), S_OK);
    }
}
