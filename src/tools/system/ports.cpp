#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>

#include "process_list.h"

#include "shared/win_handle.h"

#include <map>
#include <vector>

namespace mt::system {
namespace {

constexpr const char* states[] = {"", "closed", "listen", "syn_sent", "syn_received", "established", "fin_wait1", "fin_wait2", "close_wait", "closing", "last_ack", "time_wait", "delete_tcb"};

template<class Table, class Read>
std::vector<std::uint8_t> tableOf(Read read) {
    DWORD size = 1 << 16;
    std::vector<std::uint8_t> data;
    for (int attempt = 0; attempt < 6; ++attempt) {
        data.resize(size + (1 << 12));
        size = static_cast<DWORD>(data.size());
        const auto code = read(data.data(), &size);
        if (code == NO_ERROR) return data;
        if (code != ERROR_INSUFFICIENT_BUFFER) failWindows("tools.error.failed", code);
    }
    return std::vector<std::uint8_t>(sizeof(Table));
}

int portOf(DWORD value) { return ntohs(static_cast<u_short>(value)); }

std::string address4(DWORD value) {
    char text[INET_ADDRSTRLEN]{};
    InetNtopA(AF_INET, &value, text, sizeof(text));
    return text;
}

std::string address6(const UCHAR* value) {
    char text[INET6_ADDRSTRLEN]{};
    InetNtopA(AF_INET6, value, text, sizeof(text));
    return text;
}

struct Owner { std::string name, path, started; };

const Owner& ownerOf(std::map<DWORD, Owner>& known, std::map<std::uint32_t, std::wstring>& names, DWORD id) {
    const auto [place, fresh] = known.try_emplace(id);
    if (fresh) {
        const WinHandle process(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, id));
        const auto path = process ? processPath(process.get()) : std::wstring();
        if (path.empty() && names.empty()) names = processNames();
        place->second = {narrow(path.empty() ? (id == 4 ? L"System" : names[id]) : std::filesystem::path(path).filename().native()), narrow(path), process ? std::to_string(startOf(process.get())) : ""};
    }
    return place->second;
}

Json list(const Json&, web::Call&) {
    std::map<DWORD, Owner> owners;
    std::map<std::uint32_t, std::wstring> names;
    Json::Array items;
    const auto add = [&](std::string_view protocol, std::string local, int port, std::string remote, int remotePort, DWORD state, DWORD id) {
        const auto& owner = ownerOf(owners, names, id);
        items.emplace_back(Json::Object{{"protocol", protocol}, {"local", std::move(local)}, {"port", port}, {"remote", std::move(remote)}, {"remote_port", remotePort},
            {"state", state < std::size(states) ? states[state] : ""}, {"pid", id}, {"name", owner.name}, {"path", owner.path}, {"started", owner.started}});
    };
    const auto tcp = [](ULONG family) { return [family](void* data, DWORD* size) { return GetExtendedTcpTable(data, size, FALSE, family, TCP_TABLE_OWNER_PID_ALL, 0); }; };
    const auto udp = [](ULONG family) { return [family](void* data, DWORD* size) { return GetExtendedUdpTable(data, size, FALSE, family, UDP_TABLE_OWNER_PID, 0); }; };
    const auto tcp4 = tableOf<MIB_TCPTABLE_OWNER_PID>(tcp(AF_INET)), tcp6 = tableOf<MIB_TCP6TABLE_OWNER_PID>(tcp(AF_INET6));
    const auto udp4 = tableOf<MIB_UDPTABLE_OWNER_PID>(udp(AF_INET)), udp6 = tableOf<MIB_UDP6TABLE_OWNER_PID>(udp(AF_INET6));
    const auto& first = *reinterpret_cast<const MIB_TCPTABLE_OWNER_PID*>(tcp4.data());
    for (DWORD i = 0; i < first.dwNumEntries; ++i) {
        const auto& row = first.table[i];
        const bool open = row.dwState != MIB_TCP_STATE_LISTEN;
        add("TCP", address4(row.dwLocalAddr), portOf(row.dwLocalPort), open ? address4(row.dwRemoteAddr) : "", open ? portOf(row.dwRemotePort) : 0, row.dwState, row.dwOwningPid);
    }
    const auto& second = *reinterpret_cast<const MIB_TCP6TABLE_OWNER_PID*>(tcp6.data());
    for (DWORD i = 0; i < second.dwNumEntries; ++i) {
        const auto& row = second.table[i];
        const bool open = row.dwState != MIB_TCP_STATE_LISTEN;
        add("TCP", address6(row.ucLocalAddr), portOf(row.dwLocalPort), open ? address6(row.ucRemoteAddr) : "", open ? portOf(row.dwRemotePort) : 0, row.dwState, row.dwOwningPid);
    }
    const auto& third = *reinterpret_cast<const MIB_UDPTABLE_OWNER_PID*>(udp4.data());
    for (DWORD i = 0; i < third.dwNumEntries; ++i) add("UDP", address4(third.table[i].dwLocalAddr), portOf(third.table[i].dwLocalPort), "", 0, MIB_TCP_STATE_LISTEN, third.table[i].dwOwningPid);
    const auto& fourth = *reinterpret_cast<const MIB_UDP6TABLE_OWNER_PID*>(udp6.data());
    for (DWORD i = 0; i < fourth.dwNumEntries; ++i) add("UDP", address6(fourth.table[i].ucLocalAddr), portOf(fourth.table[i].dwLocalPort), "", 0, MIB_TCP_STATE_LISTEN, fourth.table[i].dwOwningPid);
    return Json::Object{{"items", std::move(items)}};
}

}

void addPorts(web::Module& module) {
    module.operations["system.ports.list"] = list;
    module.operations["system.ports.close"] = closeProcess;
}

}
