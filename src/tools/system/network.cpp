#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include <icmpapi.h>
#include <windns.h>
#include <winhttp.h>

#include "common.h"
#include "network.h"

#include "shared/process_launch.h"

#include <algorithm>
#include <array>
#include <memory>
#include <vector>

namespace mt::system {
namespace {

constexpr int pings = 4;
constexpr DWORD pingWait = 2000;

struct Sockets {
    Sockets() {
        WSADATA data{};
        if (const auto code = WSAStartup(MAKEWORD(2, 2), &data)) failWindows("tools.error.failed", static_cast<DWORD>(code));
    }
    ~Sockets() { WSACleanup(); }
};

std::string written(const sockaddr* address) {
    char text[INET6_ADDRSTRLEN]{};
    if (address->sa_family == AF_INET) InetNtopA(AF_INET, &reinterpret_cast<const sockaddr_in*>(address)->sin_addr, text, sizeof(text));
    else if (address->sa_family == AF_INET6) InetNtopA(AF_INET6, &reinterpret_cast<const sockaddr_in6*>(address)->sin6_addr, text, sizeof(text));
    return text;
}

template<class Item>
Json addresses(const Item* first) {
    Json::Array items;
    for (; first; first = first->Next) if (auto text = written(first->Address.lpSockaddr); !text.empty()) items.emplace_back(std::move(text));
    return items;
}

std::string kindOf(const IP_ADAPTER_ADDRESSES& adapter) {
    if (adapter.IfType == IF_TYPE_IEEE80211) return "wifi";
    if (adapter.IfType == IF_TYPE_ETHERNET_CSMACD) return "ethernet";
    return adapter.IfType == IF_TYPE_TUNNEL || adapter.IfType == IF_TYPE_PPP || adapter.IfType == IF_TYPE_PROP_VIRTUAL ? "tunnel" : "other";
}

Json adapters(const Json&, web::Call&) {
    ULONG size = 32768;
    std::vector<std::uint8_t> data;
    ULONG code = ERROR_BUFFER_OVERFLOW;
    for (int attempt = 0; attempt < 5 && code == ERROR_BUFFER_OVERFLOW; ++attempt) {
        data.resize(size);
        code = GetAdaptersAddresses(AF_UNSPEC, GAA_FLAG_INCLUDE_GATEWAYS | GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST, nullptr, reinterpret_cast<IP_ADAPTER_ADDRESSES*>(data.data()), &size);
    }
    Json::Array items;
    if (code == ERROR_NO_DATA) return Json::Object{{"items", std::move(items)}};
    if (code != NO_ERROR) failWindows("tools.error.failed", code);
    for (const auto* adapter = reinterpret_cast<const IP_ADAPTER_ADDRESSES*>(data.data()); adapter; adapter = adapter->Next) {
        if (adapter->IfType == IF_TYPE_SOFTWARE_LOOPBACK) continue;
        Json::Array own;
        for (const auto* address = adapter->FirstUnicastAddress; address; address = address->Next)
            if (auto text = written(address->Address.lpSockaddr); !text.empty()) own.emplace_back(text + "/" + std::to_string(address->OnLinkPrefixLength));
        std::string physical;
        for (ULONG i = 0; i < adapter->PhysicalAddressLength; ++i) {
            char part[4];
            sprintf_s(part, i ? "-%02X" : "%02X", adapter->PhysicalAddress[i]);
            physical += part;
        }
        const bool up = adapter->OperStatus == IfOperStatusUp;
        items.emplace_back(Json::Object{{"name", narrow(adapter->FriendlyName)}, {"device", narrow(adapter->Description)}, {"kind", kindOf(*adapter)}, {"up", up},
            {"speed", up && adapter->ReceiveLinkSpeed < 1000000000000ULL ? static_cast<std::int64_t>(adapter->ReceiveLinkSpeed) : std::int64_t{0}}, {"addresses", std::move(own)},
            {"gateways", addresses(adapter->FirstGatewayAddress)}, {"dns", addresses(adapter->FirstDnsServerAddress)}, {"physical", physical}, {"automatic", (adapter->Flags & IP_ADAPTER_DHCP_ENABLED) != 0}});
    }
    std::ranges::stable_sort(items, [](const Json& a, const Json& b) {
        const auto weight = [](const Json& item) { return (item["up"].asBool() ? 2 : 0) + (item["gateways"].asArray().empty() ? 0 : 1); };
        return weight(a) > weight(b);
    });
    return Json::Object{{"items", std::move(items)}};
}

std::wstring hostOf(const Json& input) {
    auto host = textOf(input, "host", 253);
    if (!hostText(host)) throw web::ToolError("network.host");
    return host;
}

struct IcmpFile {
    HANDLE value;
    explicit IcmpFile(bool six) : value(six ? Icmp6CreateFile() : IcmpCreateFile()) { if (value == INVALID_HANDLE_VALUE) failWindows("tools.error.failed"); }
    ~IcmpFile() { IcmpCloseHandle(value); }
    IcmpFile(const IcmpFile&) = delete;
    IcmpFile& operator=(const IcmpFile&) = delete;
};

std::optional<int> echo(HANDLE file, const sockaddr* address) {
    char sent[32]{};
    alignas(8) std::array<std::uint8_t, 1024> reply{};
    if (address->sa_family == AF_INET) {
        const auto count = IcmpSendEcho(file, reinterpret_cast<const sockaddr_in*>(address)->sin_addr.s_addr, sent, sizeof(sent), nullptr, reply.data(), static_cast<DWORD>(reply.size()), pingWait);
        const auto& answer = *reinterpret_cast<const ICMP_ECHO_REPLY*>(reply.data());
        return count && answer.Status == IP_SUCCESS ? std::optional(static_cast<int>(answer.RoundTripTime)) : std::nullopt;
    }
    sockaddr_in6 from{}, to = *reinterpret_cast<const sockaddr_in6*>(address);
    from.sin6_family = AF_INET6;
    const auto count = Icmp6SendEcho2(file, nullptr, nullptr, nullptr, &from, &to, sent, sizeof(sent), nullptr, reply.data(), static_cast<DWORD>(reply.size()), pingWait);
    const auto& answer = *reinterpret_cast<const ICMPV6_ECHO_REPLY*>(reply.data());
    return count && answer.Status == IP_SUCCESS ? std::optional(static_cast<int>(answer.RoundTripTime)) : std::nullopt;
}

Json ping(const Json& input, web::Call& call) {
    const auto host = hostOf(input);
    const Sockets sockets;
    ADDRINFOW hints{}, *raw = nullptr;
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    if (GetAddrInfoW(host.c_str(), nullptr, &hints, &raw) != 0 || !raw) throw web::ToolError("network.not_found");
    const std::unique_ptr<ADDRINFOW, decltype(&FreeAddrInfoW)> found(raw, FreeAddrInfoW);
    const auto address = written(found->ai_addr);
    const IcmpFile file(found->ai_family == AF_INET6);
    Json::Array times;
    for (int i = 0; i < pings; ++i) {
        web::stopIfAsked(call);
        const auto start = GetTickCount64();
        const auto time = echo(file.value, found->ai_addr);
        times.emplace_back(time ? Json(*time) : Json());
        call.progress(Json::Object{{"address", address}, {"times", times}});
        while (i + 1 < pings && GetTickCount64() - start < 700) {
            web::stopIfAsked(call);
            Sleep(50);
        }
    }
    return Json::Object{{"address", address}, {"times", std::move(times)}};
}

constexpr std::pair<std::string_view, int> recordTypes[] = {{"A", DNS_TYPE_A}, {"AAAA", DNS_TYPE_AAAA}, {"CNAME", DNS_TYPE_CNAME}, {"MX", DNS_TYPE_MX}, {"NS", DNS_TYPE_NS}, {"TXT", DNS_TYPE_TEXT}, {"PTR", DNS_TYPE_PTR}};

std::string recordValue(const DNS_RECORDW& record) {
    char text[INET6_ADDRSTRLEN]{};
    const auto name = [](PCWSTR value) { return value ? narrow(value) : std::string(); };
    switch (record.wType) {
    case DNS_TYPE_A: return InetNtopA(AF_INET, &record.Data.A.IpAddress, text, sizeof(text)) ? text : "";
    case DNS_TYPE_AAAA: return InetNtopA(AF_INET6, &record.Data.AAAA.Ip6Address, text, sizeof(text)) ? text : "";
    case DNS_TYPE_CNAME: case DNS_TYPE_NS: case DNS_TYPE_PTR: return name(record.Data.PTR.pNameHost);
    case DNS_TYPE_MX: return std::to_string(record.Data.MX.wPreference) + " " + name(record.Data.MX.pNameExchange);
    case DNS_TYPE_TEXT: {
        std::string all;
        for (DWORD i = 0; i < record.Data.TXT.dwStringCount; ++i) all += name(record.Data.TXT.pStringArray[i]);
        return all;
    }
    default: return {};
    }
}

Json lookup(const Json& input, web::Call&) {
    auto host = hostOf(input);
    const auto type = std::ranges::find(recordTypes, std::string_view(input["type"].asString()), &std::pair<std::string_view, int>::first);
    if (type == std::end(recordTypes)) throw web::ToolError("tools.error.input");
    if (type->second == DNS_TYPE_PTR) {
        const auto name = reverseName(host);
        if (!name) throw web::ToolError("network.address");
        host = *name;
    }
    DNS_RECORDW* raw = nullptr;
    const auto code = DnsQuery_W(host.c_str(), static_cast<WORD>(type->second), DNS_QUERY_STANDARD, nullptr, reinterpret_cast<PDNS_RECORD*>(&raw), nullptr);
    if (code == DNS_ERROR_RCODE_NAME_ERROR) throw web::ToolError("network.not_found");
    if (code != ERROR_SUCCESS && code != DNS_INFO_NO_RECORDS) failWindows("network.dns", static_cast<DWORD>(code));
    Json::Array items;
    for (const auto* record = raw; record; record = record->pNext) {
        if (record->Flags.S.Section != DnsSectionAnswer) continue;
        const auto kind = std::ranges::find(recordTypes, int{record->wType}, &std::pair<std::string_view, int>::second);
        if (kind != std::end(recordTypes)) items.emplace_back(Json::Object{{"type", kind->first}, {"value", recordValue(*record)}, {"ttl", static_cast<std::int64_t>(record->dwTtl)}});
    }
    if (raw) DnsRecordListFree(reinterpret_cast<PDNS_RECORD>(raw), DnsFreeRecordList);
    return Json::Object{{"items", std::move(items)}};
}

std::string fetchAddress(const wchar_t* host) {
    using Handle = std::unique_ptr<void, decltype(&WinHttpCloseHandle)>;
    const Handle session(WinHttpOpen(L"MultiTool", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, nullptr, nullptr, 0), WinHttpCloseHandle);
    if (!session) return {};
    WinHttpSetTimeouts(session.get(), 5000, 5000, 5000, 5000);
    const Handle connection(WinHttpConnect(session.get(), host, INTERNET_DEFAULT_HTTPS_PORT, 0), WinHttpCloseHandle);
    const Handle request(connection ? WinHttpOpenRequest(connection.get(), L"GET", L"/", nullptr, nullptr, nullptr, WINHTTP_FLAG_SECURE) : nullptr, WinHttpCloseHandle);
    if (!request || !WinHttpSendRequest(request.get(), nullptr, 0, nullptr, 0, 0, 0) || !WinHttpReceiveResponse(request.get(), nullptr)) return {};
    char text[64]{};
    DWORD count = 0;
    if (!WinHttpReadData(request.get(), text, sizeof(text) - 1, &count)) return {};
    return addressText({text, count}) ? std::string(text, count) : std::string();
}

Json publicAddress(const Json&, web::Call& call) {
    auto four = fetchAddress(L"api.ipify.org");
    web::stopIfAsked(call);
    auto six = fetchAddress(L"api6.ipify.org");
    if (four.empty() && six.empty()) throw web::ToolError("network.offline");
    return Json::Object{{"four", std::move(four)}, {"six", std::move(six)}};
}

Json flush(const Json&, web::Call&) {
    wchar_t folder[MAX_PATH]{};
    if (!GetSystemDirectoryW(folder, MAX_PATH)) failWindows("tools.error.failed");
    std::string error;
    const auto process = launchProcess(std::filesystem::path(folder) / L"ipconfig.exe", {L"/flushdns"}, &error, {}, CREATE_NO_WINDOW);
    DWORD code = 1;
    if (!process || WaitForSingleObject(process.get(), 10000) != WAIT_OBJECT_0 || !GetExitCodeProcess(process.get(), &code) || code) throw web::ToolError("network.flush", error);
    return Json::Object{};
}

}

bool addressText(const std::string& text) {
    std::array<std::uint8_t, 16> bytes{};
    return InetPtonA(AF_INET, text.c_str(), bytes.data()) == 1 || InetPtonA(AF_INET6, text.c_str(), bytes.data()) == 1;
}

bool hostText(std::wstring_view host) {
    return !host.empty() && host.front() != L'-' && std::ranges::none_of(host, [](wchar_t c) { return c <= 32 || std::wstring_view(L"/\\?#@\"'<>|&;,()[]").find(c) != std::wstring_view::npos; });
}

std::optional<std::wstring> reverseName(const std::wstring& address) {
    std::array<std::uint8_t, 16> bytes{};
    std::wstring name;
    if (InetPtonW(AF_INET, address.c_str(), bytes.data()) == 1) {
        for (int i = 3; i >= 0; --i) name += std::to_wstring(bytes[static_cast<std::size_t>(i)]) + L".";
        return name + L"in-addr.arpa";
    }
    if (InetPtonW(AF_INET6, address.c_str(), bytes.data()) != 1) return std::nullopt;
    for (auto byte = bytes.rbegin(); byte != bytes.rend(); ++byte) for (const int half : {*byte & 15, *byte >> 4}) (name += L"0123456789abcdef"[half]) += L'.';
    return name + L"ip6.arpa";
}

void addNetwork(web::Module& module) {
    auto& operations = module.operations;
    operations["system.network.adapters"] = adapters;
    operations["system.network.ping"] = ping;
    operations["system.network.lookup"] = lookup;
    operations["system.network.address"] = publicAddress;
    operations["system.network.flush"] = flush;
}

}
