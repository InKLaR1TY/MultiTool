#pragma once
#include <windows.h>
#include <oleidl.h>

#include <chrono>
#include <filesystem>
#include <functional>
#include <span>
#include <string>
#include <vector>

namespace mt {

bool installShellMenu(std::string* error = nullptr);
bool removeShellMenu(std::string* error = nullptr);
bool isShellMenuInstalled();

enum class ShellMenuState { NotInstalled, Installed, InstalledElsewhere };
ShellMenuState shellMenuState();
std::filesystem::path shellMenuExecutable();

LSTATUS installShellMenu(HKEY classes, const std::filesystem::path& executable, std::string_view language);
LSTATUS removeShellMenu(HKEY classes);
ShellMenuState shellMenuState(HKEY classes, const std::filesystem::path& executable);

struct ShellVerb {
    const wchar_t* id;
    const char* titleKey;
    const char* format;
    const char* module;
    CLSID clsid;
};

std::span<const ShellVerb> shellVerbs();
using DropFiles = std::function<void(std::vector<std::wstring>)>;
IDropTarget* createDropTarget(DropFiles receive);
struct ServerLimits {
    std::chrono::milliseconds idle = std::chrono::seconds(5);
    std::chrono::milliseconds abandoned = std::chrono::minutes(10);
};

HRESULT serveDropTarget(REFCLSID clsid, DropFiles receive, ServerLimits limits = {});

using ClipboardOpener = std::function<bool(HWND)>;
bool openClipboardWithRetry(HWND owner, const ClipboardOpener& open);
bool copyTextToClipboard(std::string_view text);

}
