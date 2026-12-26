#include "common.h"
#include "info.h"

#include "shared/win_handle.h"

#include <initguid.h>
#include <batclass.h>
#include <dxgi.h>
#include <setupapi.h>
#include <winioctl.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace mt::system {
namespace {

using Microsoft::WRL::ComPtr;
constexpr wchar_t windowsKey[] = L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion";
constexpr wchar_t boardKey[] = L"HARDWARE\\DESCRIPTION\\System\\BIOS";

std::string registryText(const wchar_t* key, const wchar_t* name) {
    wchar_t text[512]{};
    DWORD size = sizeof(text);
    if (RegGetValueW(HKEY_LOCAL_MACHINE, key, name, RRF_RT_REG_SZ | RRF_SUBKEY_WOW6464KEY, nullptr, text, &size) != ERROR_SUCCESS) return {};
    auto value = narrow(text);
    const auto first = value.find_first_not_of(' ');
    return first == value.npos ? std::string() : value.substr(first, value.find_last_not_of(' ') - first + 1);
}

std::uint32_t registryNumber(const wchar_t* key, const wchar_t* name) {
    DWORD value = 0, size = sizeof(value);
    return RegGetValueW(HKEY_LOCAL_MACHINE, key, name, RRF_RT_REG_DWORD | RRF_SUBKEY_WOW6464KEY, nullptr, &value, &size) == ERROR_SUCCESS ? value : 0;
}

Json windowsPart() {
    const auto build = registryText(windowsKey, L"CurrentBuildNumber");
    return Json::Object{{"name", windowsName(registryText(windowsKey, L"ProductName"), static_cast<std::uint32_t>(std::strtoul(build.c_str(), nullptr, 10)))},
        {"version", registryText(windowsKey, L"DisplayVersion")}, {"build", build + "." + std::to_string(registryNumber(windowsKey, L"UBR"))}, {"uptime", static_cast<std::int64_t>(GetTickCount64() / 1000)}};
}

Json processorPart() {
    DWORD size = 0;
    GetLogicalProcessorInformationEx(RelationProcessorCore, nullptr, &size);
    std::vector<std::uint8_t> data(size);
    std::int64_t cores = 0;
    if (size && GetLogicalProcessorInformationEx(RelationProcessorCore, reinterpret_cast<SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX*>(data.data()), &size))
        for (DWORD offset = 0; offset < size; offset += reinterpret_cast<const SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX*>(data.data() + offset)->Size) ++cores;
    return Json::Object{{"name", registryText(L"HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0", L"ProcessorNameString")}, {"cores", cores},
        {"threads", static_cast<std::int64_t>(GetActiveProcessorCount(ALL_PROCESSOR_GROUPS))}};
}

Json graphicsPart() {
    std::vector<Adapter> found;
    Json::Array items;
    ComPtr<IDXGIFactory1> factory;
    if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))) return items;
    ComPtr<IDXGIAdapter1> adapter;
    for (UINT i = 0; factory->EnumAdapters1(i, adapter.ReleaseAndGetAddressOf()) == S_OK; ++i) {
        DXGI_ADAPTER_DESC1 details{};
        if (FAILED(adapter->GetDesc1(&details)) || (details.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)) continue;
        found.push_back({narrow(details.Description), static_cast<std::int64_t>(details.DedicatedVideoMemory)});
    }
    for (auto& item : distinct(std::move(found))) items.emplace_back(Json::Object{{"name", std::move(item.name)}, {"memory", item.memory}});
    return items;
}

Json screensPart() {
    Json::Array items;
    EnumDisplayMonitors(nullptr, nullptr, [](HMONITOR monitor, HDC, LPRECT, LPARAM target) -> BOOL {
        MONITORINFOEXW info{};
        info.cbSize = sizeof(info);
        DEVMODEW mode{};
        mode.dmSize = sizeof(mode);
        if (GetMonitorInfoW(monitor, &info) && EnumDisplaySettingsW(info.szDevice, ENUM_CURRENT_SETTINGS, &mode))
            reinterpret_cast<Json::Array*>(target)->emplace_back(Json::Object{{"width", mode.dmPelsWidth}, {"height", mode.dmPelsHeight}, {"rate", mode.dmDisplayFrequency}});
        return TRUE;
    }, reinterpret_cast<LPARAM>(&items));
    return items;
}

Json memoryPart() {
    MEMORYSTATUSEX status{sizeof(status)};
    ULONGLONG installed = 0;
    GlobalMemoryStatusEx(&status);
    GetPhysicallyInstalledSystemMemory(&installed);
    return Json::Object{{"installed", static_cast<std::int64_t>(installed * 1024)}, {"total", static_cast<std::int64_t>(status.ullTotalPhys)}, {"free", static_cast<std::int64_t>(status.ullAvailPhys)}};
}

Json disksPart() {
    Json::Array items;
    for (int number = 0; number < 32; ++number) {
        const auto path = L"\\\\.\\PhysicalDrive" + std::to_wstring(number);
        const WinHandle disk(CreateFileW(path.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr));
        if (!disk) continue;
        STORAGE_PROPERTY_QUERY query{StorageDeviceProperty, PropertyStandardQuery, {}};
        std::array<char, 2048> data{};
        DISK_GEOMETRY_EX geometry{};
        DWORD size = 0;
        std::string name;
        if (DeviceIoControl(disk.get(), IOCTL_STORAGE_QUERY_PROPERTY, &query, sizeof(query), data.data(), static_cast<DWORD>(data.size() - 1), &size, nullptr)) {
            const auto offset = reinterpret_cast<const STORAGE_DEVICE_DESCRIPTOR*>(data.data())->ProductIdOffset;
            if (offset && offset < data.size()) name = deviceText(data.data() + offset);
        }
        const bool sized = DeviceIoControl(disk.get(), IOCTL_DISK_GET_DRIVE_GEOMETRY_EX, nullptr, 0, &geometry, sizeof(geometry), &size, nullptr) != 0;
        items.emplace_back(Json::Object{{"name", name}, {"size", sized ? geometry.DiskSize.QuadPart : 0}});
    }
    return items;
}

Json volumesPart() {
    Json::Array items;
    wchar_t drives[512]{};
    GetLogicalDriveStringsW(static_cast<DWORD>(std::size(drives) - 1), drives);
    for (const wchar_t* drive = drives; *drive; drive += wcslen(drive) + 1) {
        if (const auto kind = GetDriveTypeW(drive); kind != DRIVE_FIXED && kind != DRIVE_REMOVABLE) continue;
        wchar_t label[MAX_PATH + 1]{}, format[MAX_PATH + 1]{};
        ULARGE_INTEGER free{}, total{};
        if (!GetVolumeInformationW(drive, label, MAX_PATH + 1, nullptr, nullptr, nullptr, format, MAX_PATH + 1) || !GetDiskFreeSpaceExW(drive, &free, &total, nullptr)) continue;
        items.emplace_back(Json::Object{{"drive", narrow({drive, 2})}, {"label", narrow(label)}, {"format", narrow(format)}, {"size", static_cast<std::int64_t>(total.QuadPart)}, {"free", static_cast<std::int64_t>(free.QuadPart)}});
    }
    return items;
}

Json batteriesPart() {
    Json::Array items;
    const auto devices = SetupDiGetClassDevsW(&GUID_DEVICE_BATTERY, nullptr, nullptr, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
    if (devices == INVALID_HANDLE_VALUE) return items;
    SP_DEVICE_INTERFACE_DATA device{sizeof(device)};
    for (DWORD i = 0; i < 8 && SetupDiEnumDeviceInterfaces(devices, nullptr, &GUID_DEVICE_BATTERY, i, &device); ++i) {
        DWORD size = 0, wait = 0;
        SetupDiGetDeviceInterfaceDetailW(devices, &device, nullptr, 0, &size, nullptr);
        if (size < sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W)) continue;
        std::vector<std::uint8_t> data(size);
        auto& details = *reinterpret_cast<SP_DEVICE_INTERFACE_DETAIL_DATA_W*>(data.data());
        details.cbSize = sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W);
        if (!SetupDiGetDeviceInterfaceDetailW(devices, &device, &details, size, &size, nullptr)) continue;
        const WinHandle battery(CreateFileW(details.DevicePath, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr));
        BATTERY_QUERY_INFORMATION query{};
        if (!battery || !DeviceIoControl(battery.get(), IOCTL_BATTERY_QUERY_TAG, &wait, sizeof(wait), &query.BatteryTag, sizeof(query.BatteryTag), &size, nullptr) || !query.BatteryTag) continue;
        BATTERY_INFORMATION information{};
        query.InformationLevel = BatteryInformation;
        if (!DeviceIoControl(battery.get(), IOCTL_BATTERY_QUERY_INFORMATION, &query, sizeof(query), &information, sizeof(information), &size, nullptr) || !(information.Capabilities & BATTERY_SYSTEM_BATTERY)) continue;
        const bool relative = (information.Capabilities & BATTERY_CAPACITY_RELATIVE) != 0;
        const auto health = batteryHealth(information.FullChargedCapacity, information.DesignedCapacity);
        items.emplace_back(Json::Object{{"health", health ? Json(*health) : Json()}, {"full", relative ? 0u : information.FullChargedCapacity}, {"designed", relative ? 0u : information.DesignedCapacity},
            {"cycles", information.CycleCount}});
    }
    SetupDiDestroyDeviceInfoList(devices);
    return items;
}

Json powerPart() {
    SYSTEM_POWER_STATUS status{};
    if (!GetSystemPowerStatus(&status) || (status.BatteryFlag & 128) || status.BatteryLifePercent > 100) return {};
    return Json::Object{{"charge", static_cast<int>(status.BatteryLifePercent)}, {"plugged", status.ACLineStatus == 1},
        {"left", status.BatteryLifeTime == static_cast<DWORD>(-1) ? std::int64_t{0} : static_cast<std::int64_t>(status.BatteryLifeTime)}};
}

Json boardPart() {
    return Json::Object{{"maker", registryText(boardKey, L"SystemManufacturer")}, {"model", registryText(boardKey, L"SystemProductName")}, {"board_maker", registryText(boardKey, L"BaseBoardManufacturer")},
        {"board", registryText(boardKey, L"BaseBoardProduct")}, {"bios", registryText(boardKey, L"BIOSVersion")}, {"bios_date", registryText(boardKey, L"BIOSReleaseDate")}};
}

}

std::vector<Adapter> distinct(std::vector<Adapter> adapters) {
    std::vector<Adapter> result;
    for (auto& item : adapters)
        if (std::ranges::none_of(result, [&](const Adapter& other) { return other.name == item.name && other.memory == item.memory; })) result.push_back(std::move(item));
    return result;
}

std::string deviceText(std::string_view bytes) {
    std::string text;
    for (const char c : bytes) text += static_cast<unsigned char>(c) < 32 || static_cast<unsigned char>(c) > 126 ? ' ' : c;
    const auto first = text.find_first_not_of(' ');
    return first == text.npos ? std::string() : text.substr(first, text.find_last_not_of(' ') - first + 1);
}

std::string windowsName(std::string product, std::uint32_t build) {
    if (build >= 22000) if (const auto place = product.find("Windows 10"); place != product.npos) product.replace(place, 10, "Windows 11");
    return product;
}

std::optional<int> batteryHealth(std::uint32_t full, std::uint32_t designed) {
    if (!designed || !full || designed == BATTERY_UNKNOWN_CAPACITY || full == BATTERY_UNKNOWN_CAPACITY) return std::nullopt;
    return static_cast<int>(std::min<std::int64_t>(100, std::llround(full * 100.0 / designed)));
}

void addInfo(web::Module& module) {
    module.operations["system.info.read"] = [](const Json&, web::Call&) -> Json {
        const auto part = [](Json (*read)()) -> Json {
            try { return read(); } catch (const std::exception&) { return {}; }
        };
        return Json::Object{{"windows", part(windowsPart)}, {"processor", part(processorPart)}, {"graphics", part(graphicsPart)}, {"screens", part(screensPart)}, {"memory", part(memoryPart)}, {"disks", part(disksPart)},
            {"volumes", part(volumesPart)}, {"power", part(powerPart)}, {"batteries", part(batteriesPart)}, {"board", part(boardPart)}};
    };
}

}
