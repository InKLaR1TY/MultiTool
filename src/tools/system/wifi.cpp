#include "elevated.h"
#include "privileged.h"
#include "wifi.h"

#include <objbase.h>
#include <wlanapi.h>

#include <algorithm>
#include <cwchar>
#include <memory>
#include <vector>

namespace mt::system {
namespace {

struct WlanDeleter { void operator()(void* memory) const { WlanFreeMemory(memory); } };
template<class T> using WlanMemory = std::unique_ptr<T, WlanDeleter>;

struct Wlan {
    HANDLE value = nullptr;
    Wlan() {
        DWORD version = 0;
        if (const auto code = WlanOpenHandle(WLAN_API_VERSION_2_0, nullptr, &version, &value); code != ERROR_SUCCESS)
            code == ERROR_SERVICE_NOT_ACTIVE ? throw web::ToolError("wifi.off") : failWindows("tools.error.failed", code);
    }
    ~Wlan() { WlanCloseHandle(value, nullptr); }
    Wlan(const Wlan&) = delete;
    Wlan& operator=(const Wlan&) = delete;
};

std::wstring_view between(std::wstring_view xml, std::wstring_view name) {
    const auto open = L"<" + std::wstring(name) + L">", close = L"</" + std::wstring(name) + L">";
    const auto start = xml.find(open);
    if (start == xml.npos) return {};
    const auto end = xml.find(close, start + open.size());
    return end == xml.npos ? std::wstring_view() : xml.substr(start + open.size(), end - start - open.size());
}

std::wstring decoded(std::wstring_view text) {
    static constexpr std::pair<std::wstring_view, wchar_t> names[] = {{L"&amp;", L'&'}, {L"&lt;", L'<'}, {L"&gt;", L'>'}, {L"&quot;", L'"'}, {L"&apos;", L'\''}};
    std::wstring result;
    while (!text.empty()) {
        const auto named = std::ranges::find_if(names, [&](const auto& item) { return text.starts_with(item.first); });
        if (named != std::end(names)) {
            result += named->second;
            text.remove_prefix(named->first.size());
            continue;
        }
        if (const auto end = text.find(L';'); text.starts_with(L"&#") && end != text.npos && end <= 9) {
            const std::wstring digits(text.substr(2, end - 2));
            wchar_t* rest = nullptr;
            const bool hex = digits.starts_with(L'x');
            const auto code = std::wcstoul(digits.c_str() + (hex ? 1 : 0), &rest, hex ? 16 : 10);
            if (code && code < 0x110000 && !*rest) {
                if (code < 0x10000) result += static_cast<wchar_t>(code);
                else (result += static_cast<wchar_t>(0xD800 + ((code - 0x10000) >> 10))) += static_cast<wchar_t>(0xDC00 + ((code - 0x10000) & 0x3FF));
                text.remove_prefix(end + 1);
                continue;
            }
        }
        result += text.front();
        text.remove_prefix(1);
    }
    return result;
}

WifiProfile profile(const Wlan& wlan, const GUID& device, const std::wstring& name, bool withKey) {
    LPWSTR raw = nullptr;
    DWORD flags = withKey ? WLAN_PROFILE_GET_PLAINTEXT_KEY : 0;
    if (const auto code = WlanGetProfile(wlan.value, &device, name.c_str(), nullptr, &raw, &flags, nullptr); code != ERROR_SUCCESS)
        code == ERROR_NOT_FOUND ? throw web::ToolError("wifi.gone") : failWindows("tools.error.failed", code);
    const auto size = wcslen(raw);
    auto result = readWifiProfile({raw, size});
    SecureZeroMemory(raw, size * sizeof(wchar_t));
    WlanFreeMemory(raw);
    return result;
}

std::string guidText(const GUID& guid) {
    wchar_t text[39]{};
    StringFromGUID2(guid, text, static_cast<int>(std::size(text)));
    return narrow(text);
}

std::wstring currentProfile(const Wlan& wlan, const GUID& device) {
    WLAN_CONNECTION_ATTRIBUTES* raw = nullptr;
    DWORD size = 0;
    if (WlanQueryInterface(wlan.value, &device, wlan_intf_opcode_current_connection, nullptr, &size, reinterpret_cast<void**>(&raw), nullptr) != ERROR_SUCCESS) return {};
    const WlanMemory<WLAN_CONNECTION_ATTRIBUTES> connection(raw);
    return raw->isState == wlan_interface_state_connected ? raw->strProfileName : L"";
}

Json list(web::Call& call) {
    const Wlan wlan;
    WLAN_INTERFACE_INFO_LIST* rawDevices = nullptr;
    if (const auto code = WlanEnumInterfaces(wlan.value, nullptr, &rawDevices); code != ERROR_SUCCESS) failWindows("tools.error.failed", code);
    const WlanMemory<WLAN_INTERFACE_INFO_LIST> devices(rawDevices);
    if (!devices->dwNumberOfItems) throw web::ToolError("wifi.off");
    Json::Array items;
    for (DWORD i = 0; i < devices->dwNumberOfItems; ++i) {
        const auto& device = devices->InterfaceInfo[i];
        WLAN_PROFILE_INFO_LIST* rawProfiles = nullptr;
        if (WlanGetProfileList(wlan.value, &device.InterfaceGuid, nullptr, &rawProfiles) != ERROR_SUCCESS) continue;
        const WlanMemory<WLAN_PROFILE_INFO_LIST> profiles(rawProfiles);
        const auto current = currentProfile(wlan, device.InterfaceGuid);
        for (DWORD j = 0; j < profiles->dwNumberOfItems; ++j) {
            web::stopIfAsked(call);
            const std::wstring name = profiles->ProfileInfo[j].strProfileName;
            WifiProfile details;
            try { details = profile(wlan, device.InterfaceGuid, name, false); } catch (const web::ToolError&) { continue; }
            items.emplace_back(Json::Object{{"device", guidText(device.InterfaceGuid)}, {"profile", narrow(name)}, {"ssid", narrow(details.ssid)}, {"security", narrow(details.authentication)},
                {"hidden", details.hidden}, {"has_key", details.hasKey}, {"current", name == current}});
        }
    }
    return Json::Object{{"items", std::move(items)}};
}

struct Wanted {
    GUID device{};
    std::wstring name;
};

Wanted wanted(const Json& input) {
    onlyFields(input, {"device", "profile"});
    Wanted result{{}, textOf(input, "profile", WLAN_MAX_NAME_LENGTH)};
    if (FAILED(IIDFromString(textOf(input, "device", 38).c_str(), &result.device))) throw web::ToolError("tools.error.input");
    return result;
}

Json keyAnswer(WifiProfile& found) {
    Json answer = Json::Object{{"key", narrow(found.key)}};
    SecureZeroMemory(found.key.data(), found.key.size() * sizeof(wchar_t));
    return answer;
}

}

WifiProfile readWifiProfile(std::wstring_view xml) {
    WifiProfile result;
    const auto config = between(xml, L"SSIDConfig"), security = between(xml, L"security"), key = between(security, L"sharedKey");
    result.ssid = decoded(between(between(config, L"SSID"), L"name"));
    if (result.ssid.empty()) result.ssid = decoded(between(xml, L"name"));
    result.hidden = between(config, L"nonBroadcast") == L"true";
    result.authentication = decoded(between(between(security, L"authEncryption"), L"authentication"));
    if (result.authentication == L"open" && between(between(security, L"authEncryption"), L"encryption") == L"WEP") result.authentication = L"WEP";
    result.hasKey = !between(key, L"keyMaterial").empty();
    result.sealed = result.hasKey && between(key, L"protected") != L"false";
    if (!result.sealed) result.key = decoded(between(key, L"keyMaterial"));
    return result;
}

Json readWifiKey(const Json& input) {
    const auto [device, name] = wanted(input);
    const Wlan wlan;
    auto found = profile(wlan, device, name, true);
    if (!found.hasKey) throw web::ToolError("wifi.no_key");
    if (found.sealed) throw web::ToolError("wifi.sealed");
    return keyAnswer(found);
}

void addWifi(web::Module& module) {
    module.operations["system.wifi.list"] = [](const Json&, web::Call& call) { return list(call); };
    module.operations["system.wifi.password"] = [](const Json& input, web::Call& call) {
        const auto [device, name] = wanted(input);
        const Wlan wlan;
        auto found = profile(wlan, device, name, true);
        if (!found.hasKey) throw web::ToolError("wifi.no_key");
        return found.sealed ? elevate(call.window, "system.wifi.key", input) : keyAnswer(found);
    };
}

}
