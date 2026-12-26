#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>

#include "http_files.h"
#include "formats/encoding.h"
#include "strings.h"
#include "web/module.h"

#include <shellapi.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <format>
#include <list>
#include <mutex>
#include <thread>

namespace mt::dev {
namespace {

using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;

constexpr std::size_t maxHead = 16 * 1024;
constexpr std::size_t maxClients = 48;
constexpr std::size_t maxPerAddress = 16;
constexpr std::size_t maxEntries = 5000;
constexpr std::size_t maxPending = 300;
constexpr auto headLimit = 10s;
constexpr auto silentAfter = 1s;
constexpr auto sendLimit = 15s;
constexpr auto slowAfter = 30s;
constexpr std::uint64_t slowestRate = 1024;
constexpr auto reportEvery = 200ms;

struct Winsock {
    Winsock() { WSADATA data{}; if (WSAStartup(MAKEWORD(2, 2), &data)) throw web::ToolError("tools.error.failed", "Winsock"); }
    ~Winsock() { WSACleanup(); }
};

struct Socket {
    SOCKET value = INVALID_SOCKET;
    explicit Socket(SOCKET socket = INVALID_SOCKET) : value(socket) {}
    Socket(Socket&& other) noexcept : value(std::exchange(other.value, INVALID_SOCKET)) {}
    Socket& operator=(Socket&& other) noexcept { std::swap(value, other.value); return *this; }
    ~Socket() { if (value != INVALID_SOCKET) closesocket(value); }
};

enum class Wait { Ready, Timeout, Failed };

Wait waitFor(SOCKET socket, short events, std::chrono::milliseconds limit) {
    WSAPOLLFD item{socket, events, 0};
    const int count = WSAPoll(&item, 1, static_cast<INT>(std::max<std::int64_t>(0, limit.count())));
    if (!count) return Wait::Timeout;
    if (count < 0 || item.revents & (POLLERR | POLLNVAL)) return Wait::Failed;
    if (item.revents & events || events & POLLIN) return Wait::Ready;
    std::this_thread::sleep_for(20ms);
    return Wait::Timeout;
}

struct Line {
    std::int64_t time = 0;
    std::string client, method, path;
    int status = 0;
    std::uint64_t bytes = 0;
};

class Journal {
public:
    void add(Line line) {
        const std::lock_guard lock(mutex_);
        ++total_;
        if (lines_.size() < maxPending) lines_.push_back(std::move(line));
    }

    Json take() {
        std::vector<Line> lines;
        std::uint64_t total = 0;
        {
            const std::lock_guard lock(mutex_);
            lines.swap(lines_);
            total = total_;
        }
        if (lines.empty()) return {};
        Json::Array items;
        for (auto& line : lines)
            items.emplace_back(Json::Object{{"time", line.time}, {"client", std::move(line.client)}, {"method", std::move(line.method)}, {"path", std::move(line.path)}, {"status", line.status}, {"bytes", line.bytes}});
        return Json::Object{{"log", std::move(items)}, {"requests", total}};
    }

private:
    std::mutex mutex_;
    std::vector<Line> lines_;
    std::uint64_t total_ = 0;
};

struct Site {
    Root root;
    bool lan = false, listing = true;
    std::string computer;
    Journal journal;
};

class Connection {
public:
    Connection(SOCKET socket, std::string client, Site& site, const std::atomic<bool>& stopping, std::atomic<bool>& asked, const std::atomic<bool>& dropped) : socket_(socket), site_(site), stopping_(stopping), dropped_(dropped), asked_(asked) { line_.client = std::move(client); }

    void serve() {
        u_long on = 1;
        ioctlsocket(socket_, FIONBIO, &on);
        line_.time = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
        std::string head;
        const int failed = receive(head);
        asked_ = true;
        if (failed < 0) return;
        if (failed) fail(failed);
        else if (const auto request = readRequest(head)) answer(*request);
        else fail(400);
        shutdown(socket_, SD_SEND);
        const auto end = Clock::now() + 500ms;
        std::array<char, 4096> rest;
        while (!stopping_ && Clock::now() < end) {
            const auto state = waitFor(socket_, POLLIN, 100ms);
            if (state == Wait::Failed) break;
            if (state == Wait::Ready && recv(socket_, rest.data(), static_cast<int>(rest.size()), 0) <= 0) break;
        }
        if (line_.status) site_.journal.add(std::move(line_));
    }

private:
    int receive(std::string& head) {
        const auto end = Clock::now() + headLimit;
        std::array<char, 4096> part;
        for (;;) {
            if (stopping_ || dropped_) return -1;
            const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(end - Clock::now());
            if (left <= 0ms) return head.empty() ? -1 : 408;
            const auto state = waitFor(socket_, POLLIN, std::min(left, 100ms));
            if (state == Wait::Failed) return -1;
            if (state == Wait::Timeout) continue;
            const int count = recv(socket_, part.data(), static_cast<int>(part.size()), 0);
            if (count <= 0) {
                if (count < 0 && WSAGetLastError() == WSAEWOULDBLOCK) continue;
                return -1;
            }
            const auto from = head.size() < 3 ? 0 : head.size() - 3;
            head.append(part.data(), static_cast<std::size_t>(count));
            if (const auto found = head.find("\r\n\r\n", from); found != head.npos) {
                head.resize(found + 4);
                return head.size() > maxHead ? 431 : 0;
            }
            if (head.size() > maxHead) return 431;
        }
    }

    bool send(const char* data, std::size_t size) {
        while (size) {
            if (stopping_) return false;
            const int count = ::send(socket_, data, static_cast<int>(std::min<std::size_t>(size, 1 << 20)), 0);
            if (count > 0) {
                data += count;
                size -= static_cast<std::size_t>(count);
                sent_ += static_cast<std::uint64_t>(count);
                moved_ = Clock::now();
                continue;
            }
            if (WSAGetLastError() != WSAEWOULDBLOCK) return false;
            const auto now = Clock::now();
            const auto age = std::chrono::duration_cast<std::chrono::seconds>(now - started_);
            if (now - moved_ > sendLimit || (age > slowAfter && sent_ / static_cast<std::uint64_t>(age.count()) < slowestRate)) return false;
            if (waitFor(socket_, POLLOUT, 200ms) == Wait::Failed) return false;
        }
        return true;
    }

    static std::string_view reason(int status) {
        switch (status) {
        case 200: return "OK";
        case 206: return "Partial Content";
        case 301: return "Moved Permanently";
        case 304: return "Not Modified";
        case 400: return "Bad Request";
        case 403: return "Forbidden";
        case 404: return "Not Found";
        case 405: return "Method Not Allowed";
        case 408: return "Request Timeout";
        case 416: return "Range Not Satisfiable";
        case 421: return "Misdirected Request";
        case 431: return "Request Header Fields Too Large";
        default: return "Error";
        }
    }

    bool begin(int status, const std::string& headers) {
        line_.status = status;
        started_ = moved_ = Clock::now();
        const auto text = std::format("HTTP/1.1 {} {}\r\nConnection: close\r\nX-Content-Type-Options: nosniff\r\nCross-Origin-Resource-Policy: same-origin\r\nCache-Control: no-cache\r\n{}\r\n", status, reason(status), headers);
        return send(text.data(), text.size());
    }

    void page(int status, std::string_view type, const std::string& body, const std::string& extra = {}) {
        if (begin(status, std::format("Content-Type: {}\r\nContent-Length: {}\r\n{}", type, body.size(), extra)) && !head_ && send(body.data(), body.size())) line_.bytes = body.size();
    }

    void fail(int status, const std::string& extra = {}) { page(status, "text/plain; charset=utf-8", std::format("{} {}\n", status, reason(status)), extra); }

    void answer(const HttpRequest& request) {
        line_.method = request.method.substr(0, 16);
        line_.path = request.target.substr(0, std::min<std::size_t>(request.target.find_first_of("?#"), 1000));
        head_ = request.method == "HEAD";
        if (request.method != "GET" && !head_) return fail(405, "Allow: GET, HEAD\r\n");
        if (const auto host = request.header("host"); !(host.empty() && request.minor == 0) && !allowedHost(host, site_.lan, site_.computer)) return fail(421);
        auto parts = pathParts(request.target);
        if (!parts) return fail(request.target.starts_with('/') ? 404 : 400);
        const bool slash = line_.path.ends_with('/') || line_.path.ends_with("%2F") || line_.path.ends_with("%2f");
        BY_HANDLE_FILE_INFORMATION info{};
        auto file = site_.root.open(*parts, info);
        if (!file) return fail(404);
        if (!(info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) return slash ? fail(404) : give(request, file, info, parts->back());
        std::string path = "/";
        for (const auto& part : *parts) path += wideToUtf8(part).value_or("") + "/";
        if (!slash) return fail(301, "Location: " + encodePath(path) + "\r\n");
        for (const auto* name : {L"index.html", L"index.htm"}) {
            parts->push_back(name);
            BY_HANDLE_FILE_INFORMATION found{};
            if (const auto index = site_.root.open(*parts, found); index && !(found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) return give(request, index, found, name);
            parts->pop_back();
        }
        if (!site_.listing) return fail(403);
        page(200, "text/html; charset=utf-8", listingPage(path, Root::list(file, maxEntries), parts->empty()), "Content-Security-Policy: default-src 'none'; style-src 'unsafe-inline'\r\n");
    }

    static std::string typeOf(const std::wstring& name, std::string_view sample) {
        const auto type = mimeType(name);
        const bool text = type.starts_with("text/") || type == "application/json" || type == "application/xml" || type == "image/svg+xml";
        if (!text) return std::string(type);
        const auto detected = formats::detectEncoding(formats::asBytes(sample));
        if (detected.encoding == formats::Encoding::Utf8) return std::string(type) + "; charset=utf-8";
        return type == "text/html" || type == "application/xml" || type == "image/svg+xml" ? std::string(type) : std::string(type) + "; charset=" + std::string(formats::encodingName(detected.encoding));
    }

    static std::optional<std::size_t> read(const FileHandle& file, std::uint64_t offset, std::span<char> buffer) {
        OVERLAPPED place{};
        place.Offset = static_cast<DWORD>(offset);
        place.OffsetHigh = static_cast<DWORD>(offset >> 32);
        DWORD count = 0;
        if (!ReadFile(file.value, buffer.data(), static_cast<DWORD>(buffer.size()), &count, &place) && GetLastError() != ERROR_HANDLE_EOF) return std::nullopt;
        return count;
    }

    void give(const HttpRequest& request, const FileHandle& file, const BY_HANDLE_FILE_INFORMATION& info, const std::wstring& name) {
        const std::uint64_t size = static_cast<std::uint64_t>(info.nFileSizeHigh) << 32 | info.nFileSizeLow;
        const std::uint64_t modified = static_cast<std::uint64_t>(info.ftLastWriteTime.dwHighDateTime) << 32 | info.ftLastWriteTime.dwLowDateTime;
        const auto tag = std::format("\"{:x}-{:x}\"", modified, size), date = httpDate(modified);
        const auto marks = std::format("ETag: {}\r\nLast-Modified: {}\r\nAccept-Ranges: bytes\r\n", tag, date);
        const auto match = request.header("if-none-match");
        if (!match.empty() ? match == "*" || match.find(tag) != match.npos : !date.empty() && request.header("if-modified-since") == date) { begin(304, marks); return; }
        ByteRange range{0, size ? size - 1 : 0};
        const auto condition = request.header("if-range");
        const auto kind = head_ || (!condition.empty() && condition != tag && condition != date) ? RangeKind::Whole : readRange(request.header("range"), size, range);
        if (kind == RangeKind::Wrong) return fail(416, std::format("Content-Range: bytes */{}\r\n", size));
        std::vector<char> buffer(256 * 1024);
        const auto sample = read(file, 0, std::span(buffer).first(65536));
        if (!sample) return fail(404);
        const auto type = typeOf(name, {buffer.data(), *sample});
        const auto length = size ? range.last - range.first + 1 : 0;
        const auto part = kind == RangeKind::Part ? std::format("Content-Range: bytes {}-{}/{}\r\n", range.first, range.last, size) : std::string();
        if (!begin(kind == RangeKind::Part ? 206 : 200, std::format("Content-Type: {}\r\nContent-Length: {}\r\n{}{}", type, length, marks, part)) || head_) return;
        for (std::uint64_t done = 0; done < length;) {
            const auto count = read(file, range.first + done, std::span(buffer).first(static_cast<std::size_t>(std::min<std::uint64_t>(buffer.size(), length - done))));
            if (!count || !*count || !send(buffer.data(), *count)) return;
            done += *count;
            line_.bytes = done;
        }
    }

    SOCKET socket_;
    Site& site_;
    const std::atomic<bool>& stopping_;
    const std::atomic<bool>& dropped_;
    std::atomic<bool>& asked_;
    Line line_;
    bool head_ = false;
    std::uint64_t sent_ = 0;
    Clock::time_point started_ = Clock::now(), moved_ = started_;
};

struct Client {
    Socket socket;
    std::string address;
    Clock::time_point since = Clock::now();
    std::atomic<bool> done{false}, asked{false}, dropped{false};
    std::jthread thread;
};

class Clients {
public:
    explicit Clients(Site& site) : site_(site) {}
    ~Clients() {
        stopping_ = true;
        for (auto& client : list_) shutdown(client.socket.value, SD_BOTH);
    }

    bool full() {
        list_.remove_if([](const Client& client) { return client.done.load(); });
        return list_.size() >= maxClients;
    }

    void makeRoom() {
        const auto silent = std::ranges::find_if(list_, [](const Client& client) { return !client.asked && Clock::now() - client.since > silentAfter; });
        if (silent != list_.end()) silent->dropped = true;
    }

    void add(Socket socket, std::string address) {
        if (std::ranges::count(list_, address, &Client::address) >= static_cast<std::ptrdiff_t>(maxPerAddress) && site_.lan && address != "127.0.0.1") return;
        auto& client = list_.emplace_back();
        client.socket = std::move(socket);
        client.address = std::move(address);
        client.thread = std::jthread([this, &client] {
            try { Connection(client.socket.value, client.address, site_, stopping_, client.asked, client.dropped).serve(); } catch (...) {}
            client.done = true;
        });
    }

private:
    Site& site_;
    std::atomic<bool> stopping_{false};
    std::list<Client> list_;
};

Json::Array lanAddresses() {
    Json::Array result;
    ULONG size = 32768;
    std::vector<std::byte> buffer(size);
    const auto list = [&] { return reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buffer.data()); };
    constexpr ULONG flags = GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER;
    auto status = GetAdaptersAddresses(AF_INET, flags, nullptr, list(), &size);
    if (status == ERROR_BUFFER_OVERFLOW) {
        buffer.resize(size);
        status = GetAdaptersAddresses(AF_INET, flags, nullptr, list(), &size);
    }
    if (status != NO_ERROR) return result;
    for (const auto* adapter = list(); adapter; adapter = adapter->Next) {
        if (adapter->OperStatus != IfOperStatusUp || adapter->IfType == IF_TYPE_SOFTWARE_LOOPBACK) continue;
        for (const auto* address = adapter->FirstUnicastAddress; address; address = address->Next) {
            char text[INET_ADDRSTRLEN]{};
            const auto& place = reinterpret_cast<const sockaddr_in*>(address->Address.lpSockaddr)->sin_addr;
            if (inet_ntop(AF_INET, &place, text, sizeof(text)) && !std::string_view(text).starts_with("169.254.")) result.emplace_back(std::string(text));
        }
    }
    return result;
}

std::string computerName() {
    std::wstring name(256, L'\0');
    DWORD size = static_cast<DWORD>(name.size());
    if (!GetComputerNameExW(ComputerNameDnsHostname, name.data(), &size)) return {};
    name.resize(size);
    return wideToUtf8(name).value_or("");
}

Json run(const Json& input, web::Call& call) {
    const auto port = input["port"].asInt(-1);
    if (port < 0 || port > 65535) throw web::ToolError("error.port");
    Site site{Root(utf8ToWide(input["folder"].asString()).value_or(L"")), input["lan"].asBool(), input["listing"].asBool(true), computerName(), {}};
    const Winsock winsock;
    Socket listener(WSASocketW(AF_INET, SOCK_STREAM, IPPROTO_TCP, nullptr, 0, WSA_FLAG_OVERLAPPED | WSA_FLAG_NO_HANDLE_INHERIT));
    if (listener.value == INVALID_SOCKET) throw web::ToolError("tools.error.failed", std::to_string(WSAGetLastError()));
    BOOL yes = TRUE;
    setsockopt(listener.value, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reinterpret_cast<const char*>(&yes), sizeof(yes));
    sockaddr_in place{};
    place.sin_family = AF_INET;
    place.sin_port = htons(static_cast<u_short>(port));
    place.sin_addr.s_addr = htonl(site.lan ? INADDR_ANY : INADDR_LOOPBACK);
    if (bind(listener.value, reinterpret_cast<const sockaddr*>(&place), sizeof(place)) || listen(listener.value, SOMAXCONN)) {
        const auto code = WSAGetLastError();
        if (code == WSAEADDRINUSE || code == WSAEACCES) throw web::ToolError("error.busy", std::to_string(port));
        throw web::ToolError("tools.error.failed", std::to_string(code));
    }
    int size = sizeof(place);
    getsockname(listener.value, reinterpret_cast<sockaddr*>(&place), &size);
    u_long on = 1;
    ioctlsocket(listener.value, FIONBIO, &on);
    if (call.progress) call.progress(Json::Object{{"port", static_cast<int>(ntohs(place.sin_port))}, {"addresses", site.lan ? lanAddresses() : Json::Array{}}});
    {
        Clients clients(site);
        auto reported = Clock::now();
        while (!call.stop.stop_requested()) {
            const auto state = waitFor(listener.value, POLLIN, 100ms);
            if (state == Wait::Failed) throw web::ToolError("tools.error.failed", std::to_string(WSAGetLastError()));
            if (state == Wait::Ready && clients.full()) {
                clients.makeRoom();
                std::this_thread::sleep_for(20ms);
            } else if (state == Wait::Ready) {
                sockaddr_in from{};
                int length = sizeof(from);
                Socket client(accept(listener.value, reinterpret_cast<sockaddr*>(&from), &length));
                char text[INET_ADDRSTRLEN]{};
                if (client.value != INVALID_SOCKET && inet_ntop(AF_INET, &from.sin_addr, text, sizeof(text))) {
                    SetHandleInformation(reinterpret_cast<HANDLE>(client.value), HANDLE_FLAG_INHERIT, 0);
                    clients.add(std::move(client), text);
                }
            }
            if (Clock::now() - reported < reportEvery) continue;
            reported = Clock::now();
            if (auto lines = site.journal.take(); !lines.isNull() && call.progress) call.progress(std::move(lines));
        }
    }
    if (auto lines = site.journal.take(); !lines.isNull() && call.progress) call.progress(std::move(lines));
    return Json::Object{{"stopped", true}};
}

Json browse(const Json& input, web::Call& call) {
    const auto port = input["port"].asInt();
    if (port < 1 || port > 65535) throw web::ToolError("tools.error.input");
    const auto address = std::format(L"http://127.0.0.1:{}/", port);
    if (reinterpret_cast<std::intptr_t>(ShellExecuteW(call.window, L"open", address.c_str(), nullptr, nullptr, SW_SHOWNORMAL)) <= 32) throw web::ToolError("error.browser");
    return Json::Object{};
}

}

void addServer(web::Module& module) {
    module.operations["dev.server.run"] = run;
    module.operations["dev.server.browse"] = browse;
}

}
