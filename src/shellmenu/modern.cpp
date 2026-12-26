#include "modern.h"

#include "shared/i18n.h"
#include "shared/modules.h"
#include "shared/paths.h"
#include "shared/settings.h"
#include "shared/strings.h"
#include "shared/win_handle.h"
#include "shellmenu.h"

#include <AppxPackaging.h>
#include <appmodel.h>
#include <sddl.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <winrt/Windows.ApplicationModel.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Management.Deployment.h>
#include <wrl/client.h>

#include <format>

namespace mt {
namespace {

using Microsoft::WRL::ComPtr;
constexpr wchar_t packageName[] = L"MultiTool.ExplorerMenu";
constexpr wchar_t packagePublisher[] = L"CN=MultiTool, OID.2.25.311729368913984317654407730594956997722=1";
constexpr wchar_t softwarePath[] = L"Software";
constexpr int otherUser = 3, declined = 4;

struct Key {
    HKEY value = nullptr;
    ~Key() { if (value) RegCloseKey(value); }
};

struct Apartment {
    HRESULT state = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    ~Apartment() { if (SUCCEEDED(state)) CoUninitialize(); }
};

struct TemporaryFile {
    std::filesystem::path path;
    ~TemporaryFile() { DeleteFileW(path.c_str()); }
};

LSTATUS put(HKEY key, const wchar_t* name, DWORD type, const std::wstring& value) {
    return RegSetValueExW(key, name, 0, type, reinterpret_cast<const BYTE*>(value.c_str()), static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t)));
}

std::wstring familyName() {
    PACKAGE_ID id{};
    id.processorArchitecture = PROCESSOR_ARCHITECTURE_AMD64;
    id.name = const_cast<PWSTR>(packageName);
    id.publisher = const_cast<PWSTR>(packagePublisher);
    wchar_t family[PACKAGE_FAMILY_NAME_MAX_LENGTH + 1]{};
    UINT32 size = static_cast<UINT32>(std::size(family));
    return PackageFamilyNameFromId(&id, &size, family) == ERROR_SUCCESS ? family : L"";
}

std::wstring currentUser() {
    HANDLE raw = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &raw)) return {};
    const WinHandle token(raw);
    alignas(TOKEN_USER) std::byte buffer[256];
    DWORD size = 0;
    PWSTR text = nullptr;
    if (!GetTokenInformation(raw, TokenUser, buffer, sizeof(buffer), &size) ||
        !ConvertSidToStringSidW(reinterpret_cast<TOKEN_USER*>(buffer)->User.Sid, &text)) return {};
    std::wstring result = text;
    LocalFree(text);
    return result;
}

std::string hexCode(DWORD code) { return std::format("0x{:08X}", code); }

HRESULT removePackages() {
    try {
        const winrt::Windows::Management::Deployment::PackageManager manager;
        for (const auto& package : manager.FindPackagesForUser(L"", familyName())) {
            const auto result = manager.RemovePackageAsync(package.Id().FullName()).get();
            if (const auto code = result.ExtendedErrorCode(); FAILED(code)) return code;
        }
        return S_OK;
    } catch (const winrt::hresult_error& error) {
        return error.code();
    }
}

}

bool modernMenuPossible() {
    using Version = LONG(WINAPI*)(OSVERSIONINFOW*);
    const auto version = reinterpret_cast<Version>(reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion")));
    OSVERSIONINFOW info{sizeof(info)};
    return version && version(&info) == 0 && info.dwBuildNumber >= 22000;
}

bool modernMenuInstalled() {
    const auto family = familyName();
    UINT32 count = 0, size = 0;
    return !family.empty() && GetPackagesByPackageFamily(family.c_str(), &count, nullptr, &size, nullptr) == ERROR_INSUFFICIENT_BUFFER && count;
}

std::filesystem::path modernMenuProgram() {
    const auto path = std::wstring(softwarePath) + L"\\" + modernMenuKey;
    wchar_t value[32768]{};
    DWORD size = sizeof(value);
    return RegGetValueW(HKEY_CURRENT_USER, path.c_str(), L"Program", RRF_RT_REG_SZ, nullptr, value, &size) == ERROR_SUCCESS ? value : L"";
}

LSTATUS writeModernItems(HKEY software, const std::filesystem::path& executable, std::string_view language) {
    const auto label = [&](std::string_view key) { return utf8ToWide(tr(key, language)).value_or(L""); };
    std::wstring items;
    const auto add = [&](const ShellVerb& verb) {
        if (!moduleInstalled(verb.module)) return;
        items += std::wstring(verb.id) + L"\t" + (verb.format ? label("menu.convert") + L": " : L"") + label(verb.titleKey) + L'\0';
    };
    const auto verbs = shellVerbs();
    if (!verbs.empty()) add(verbs.back());
    for (std::size_t i = 0; i + 1 < verbs.size(); ++i) add(verbs[i]);
    Key key;
    auto status = RegCreateKeyExW(software, modernMenuKey, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &key.value, nullptr);
    if (status == ERROR_SUCCESS) status = put(key.value, L"Program", REG_SZ, executable.native());
    if (status == ERROR_SUCCESS) status = put(key.value, L"Title", REG_SZ, label("menu.tray"));
    if (status == ERROR_SUCCESS) status = put(key.value, L"Items", REG_MULTI_SZ, items);
    return status;
}

LSTATUS removeModernItems(HKEY software) {
    const auto status = RegDeleteTreeW(software, modernMenuKey);
    return status == ERROR_FILE_NOT_FOUND || status == ERROR_PATH_NOT_FOUND ? ERROR_SUCCESS : status;
}

bool refreshModernMenu(std::string_view language) {
    Key software;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, softwarePath, 0, KEY_READ | KEY_WRITE, &software.value) != ERROR_SUCCESS) return false;
    return (modernMenuInstalled() ? writeModernItems(software.value, shellMenuExecutable(), language) : removeModernItems(software.value)) == ERROR_SUCCESS;
}

std::string modernManifest(std::string_view version) {
    const auto name = wideToUtf8(packageName).value_or(""), publisher = wideToUtf8(packagePublisher).value_or(""), clsid = wideToUtf8(modernMenuClass).value_or("");
    std::string types;
    for (const auto* type : {"*", "Directory"})
        types += std::format(R"(<desktop5:ItemType Type="{}"><desktop5:Verb Id="MultiTool" Clsid="{}"/></desktop5:ItemType>)", type, clsid);
    return std::format(R"(<?xml version="1.0" encoding="utf-8"?>
<Package IgnorableNamespaces="uap uap10 rescap com desktop4 desktop5"
  xmlns="http://schemas.microsoft.com/appx/manifest/foundation/windows10"
  xmlns:uap="http://schemas.microsoft.com/appx/manifest/uap/windows10"
  xmlns:uap10="http://schemas.microsoft.com/appx/manifest/uap/windows10/10"
  xmlns:rescap="http://schemas.microsoft.com/appx/manifest/foundation/windows10/restrictedcapabilities"
  xmlns:com="http://schemas.microsoft.com/appx/manifest/com/windows10"
  xmlns:desktop4="http://schemas.microsoft.com/appx/manifest/desktop/windows10/4"
  xmlns:desktop5="http://schemas.microsoft.com/appx/manifest/desktop/windows10/5">
  <Identity Name="{0}" Publisher="{1}" Version="{2}.0" ProcessorArchitecture="x64"/>
  <Properties>
    <DisplayName>MultiTool</DisplayName>
    <PublisherDisplayName>MultiTool</PublisherDisplayName>
    <Logo>logo.png</Logo>
  </Properties>
  <Resources><Resource Language="en-us"/></Resources>
  <Dependencies><TargetDeviceFamily Name="Windows.Desktop" MinVersion="10.0.22000.0" MaxVersionTested="10.0.26100.0"/></Dependencies>
  <Capabilities><rescap:Capability Name="runFullTrust"/></Capabilities>
  <Applications>
    <Application Id="MultiTool" Executable="mt-shell.exe" uap10:TrustLevel="mediumIL" uap10:RuntimeBehavior="packagedClassicApp">
      <uap:VisualElements AppListEntry="none" DisplayName="MultiTool" Description="MultiTool" BackgroundColor="transparent" Square150x150Logo="logo.png" Square44x44Logo="logo.png"/>
      <Extensions>
        <desktop4:Extension Category="windows.fileExplorerContextMenus">
          <desktop4:FileExplorerContextMenus>{3}</desktop4:FileExplorerContextMenus>
        </desktop4:Extension>
        <com:Extension Category="windows.comServer">
          <com:ComServer>
            <com:SurrogateServer DisplayName="MultiTool"><com:Class Id="{4}" Path="mt-menu.dll" ThreadingModel="STA"/></com:SurrogateServer>
          </com:ComServer>
        </com:Extension>
      </Extensions>
    </Application>
  </Applications>
</Package>
)", name, publisher, version, types, clsid);
}

HRESULT buildModernPackage(const std::filesystem::path& target, const std::filesystem::path& library, const std::filesystem::path& program, std::string_view version,
    std::span<const std::byte> logo) {
    ComPtr<IAppxFactory> factory;
    ComPtr<IUri> hash;
    ComPtr<IStream> output, manifest, picture;
    ComPtr<IAppxPackageWriter> writer;
    auto result = CoCreateInstance(__uuidof(AppxFactory), nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory));
    if (SUCCEEDED(result)) result = CreateUri(L"http://www.w3.org/2001/04/xmlenc#sha256", Uri_CREATE_CANONICALIZE, 0, &hash);
    if (SUCCEEDED(result)) result = SHCreateStreamOnFileEx(target.c_str(), STGM_CREATE | STGM_WRITE | STGM_SHARE_EXCLUSIVE, FILE_ATTRIBUTE_NORMAL, TRUE, nullptr, &output);
    if (FAILED(result)) return result;
    APPX_PACKAGE_SETTINGS settings{FALSE, hash.Get()};
    result = factory->CreatePackageWriter(output.Get(), &settings, &writer);
    const auto add = [&](const wchar_t* name, const wchar_t* type, IStream* data) {
        return data ? writer->AddPayloadFile(name, type, APPX_COMPRESSION_OPTION_NORMAL, data) : E_OUTOFMEMORY;
    };
    const auto addFile = [&](const wchar_t* name, const std::filesystem::path& file) {
        ComPtr<IStream> data;
        const auto opened = SHCreateStreamOnFileEx(file.c_str(), STGM_READ | STGM_SHARE_DENY_WRITE, 0, FALSE, nullptr, &data);
        return FAILED(opened) ? opened : add(name, L"application/x-msdownload", data.Get());
    };
    if (SUCCEEDED(result)) result = addFile(L"mt-menu.dll", library);
    if (SUCCEEDED(result)) result = addFile(L"mt-shell.exe", program);
    picture.Attach(SHCreateMemStream(reinterpret_cast<const BYTE*>(logo.data()), static_cast<UINT>(logo.size())));
    if (SUCCEEDED(result)) result = add(L"logo.png", L"image/png", picture.Get());
    const auto text = modernManifest(version);
    manifest.Attach(SHCreateMemStream(reinterpret_cast<const BYTE*>(text.data()), static_cast<UINT>(text.size())));
    if (SUCCEEDED(result)) result = manifest ? writer->Close(manifest.Get()) : E_OUTOFMEMORY;
    return result;
}

int installModernPackage(std::wstring_view user, std::span<const std::byte> logo) {
    if (user.empty() || user != currentUser()) return otherUser;
    const Apartment apartment;
    GUID guid{};
    wchar_t name[40]{};
    if (const auto made = CoCreateGuid(&guid); FAILED(made)) return made;
    StringFromGUID2(guid, name, static_cast<int>(std::size(name)));
    const TemporaryFile file{std::filesystem::temp_directory_path() / (std::wstring(L"MultiTool-") + name + L".msix")};
    if (const auto built = buildModernPackage(file.path, executableDir() / L"modules" / L"mt-menu.dll", shellMenuExecutable(), MT_VERSION, logo); FAILED(built)) return built;
    if (const auto removed = removePackages(); FAILED(removed)) return removed;
    try {
        using namespace winrt::Windows::Management::Deployment;
        AddPackageOptions options;
        options.AllowUnsigned(true);
        options.ForceUpdateFromAnyVersion(true);
        const auto result = PackageManager().AddPackageByUriAsync(winrt::Windows::Foundation::Uri(L"file:///" + file.path.generic_wstring()), options).get();
        return result.ExtendedErrorCode();
    } catch (const winrt::hresult_error& error) {
        return error.code();
    }
}

ModernResult changeModernMenu(bool enabled, HWND owner) {
    if (!modernMenuPossible()) return {"shell.modern.error.windows", {}};
    const Apartment apartment;
    DWORD code = 0;
    if (enabled) {
        const auto program = shellMenuExecutable();
        const auto arguments = L"--modern-menu " + currentUser();
        SHELLEXECUTEINFOW info{sizeof(info)};
        info.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC | SEE_MASK_FLAG_NO_UI;
        info.hwnd = owner;
        info.lpVerb = L"runas";
        info.lpFile = program.c_str();
        info.lpParameters = arguments.c_str();
        info.nShow = SW_HIDE;
        if (!ShellExecuteExW(&info)) code = GetLastError() == ERROR_CANCELLED ? declined : HRESULT_FROM_WIN32(GetLastError());
        else {
            const WinHandle process(info.hProcess);
            if (WaitForSingleObject(process.get(), 300000) != WAIT_OBJECT_0) code = HRESULT_FROM_WIN32(ERROR_TIMEOUT);
            else if (!GetExitCodeProcess(process.get(), &code)) code = HRESULT_FROM_WIN32(GetLastError());
        }
    } else {
        code = static_cast<DWORD>(removePackages());
    }
    if (code == declined) return {"shell.modern.error.declined", {}};
    if (code == otherUser) return {"shell.modern.error.user", {}};
    if (code || modernMenuInstalled() != enabled) return {"shell.modern.error.system", hexCode(code)};
    if (!refreshModernMenu(Settings::load().root["language"].asString())) return {"shell.modern.error.system", "registry"};
    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
    return {};
}

}
