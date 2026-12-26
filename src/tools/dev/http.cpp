#include "strings.h"
#include "web/module.h"

#include <windows.h>
#include <wincrypt.h>
#include <winhttp.h>

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <vector>

namespace mt::dev {
namespace {

using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;

constexpr std::size_t maxBody = 20 * 1024 * 1024;
constexpr std::size_t maxHeaders = 100;
constexpr int maxHops = 10;
constexpr DWORD chunk = 64 * 1024;

struct Handle {
    HINTERNET value = nullptr;
    explicit Handle(HINTERNET handle = nullptr) : value(handle) {}
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    ~Handle() { if (value) WinHttpCloseHandle(value); }
};

struct Header { std::string name, value; };

struct Address {
    std::wstring host, path;
    INTERNET_PORT port = 0;
    bool secure = false;

    bool sameSite(const Address& other) const { return port == other.port && secure == other.secure && equalsIgnoreCase(host, other.host); }
};

struct Answer {
    int status = 0;
    std::string reason, version, headers, location;
    std::vector<char> body;
    bool truncated = false;
    std::int64_t waited = 0;
};

[[noreturn]] void fail(DWORD code, DWORD secure = 0) {
    switch (code) {
    case ERROR_WINHTTP_NAME_NOT_RESOLVED: throw web::ToolError("error.name");
    case ERROR_WINHTTP_CANNOT_CONNECT: throw web::ToolError("error.connect");
    case ERROR_WINHTTP_TIMEOUT: throw web::ToolError("error.timeout");
    case ERROR_WINHTTP_CONNECTION_ERROR: throw web::ToolError("error.closed");
    case ERROR_WINHTTP_INVALID_SERVER_RESPONSE: throw web::ToolError("error.answer");
    case ERROR_WINHTTP_HEADER_SIZE_OVERFLOW: throw web::ToolError("error.answer");
    case ERROR_WINHTTP_CLIENT_AUTH_CERT_NEEDED: throw web::ToolError("error.client_certificate");
    case ERROR_WINHTTP_SECURE_FAILURE:
        if (secure & WINHTTP_CALLBACK_STATUS_FLAG_CERT_DATE_INVALID) throw web::ToolError("error.tls.date");
        if (secure & WINHTTP_CALLBACK_STATUS_FLAG_CERT_CN_INVALID) throw web::ToolError("error.tls.name");
        if (secure & WINHTTP_CALLBACK_STATUS_FLAG_INVALID_CA) throw web::ToolError("error.tls.issuer");
        if (secure & WINHTTP_CALLBACK_STATUS_FLAG_CERT_REVOKED) throw web::ToolError("error.tls.revoked");
        throw web::ToolError("error.tls");
    default: throw web::ToolError("error.network", std::to_string(code));
    }
}

class Exchange {
public:
    Exchange(web::Call& call, Clock::time_point end) : call_(call), end_(end), buffer_(chunk) {}
    Exchange(const Exchange&) = delete;
    Exchange& operator=(const Exchange&) = delete;

    ~Exchange() {
        if (!request_) return;
        WinHttpCloseHandle(request_);
        std::unique_lock lock(mutex_);
        changed_.wait(lock, [this] { return closed_; });
    }

    void open(HINTERNET connection, const std::wstring& method, const Address& address) {
        const auto request = WinHttpOpenRequest(connection, method.c_str(), address.path.c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, (address.secure ? WINHTTP_FLAG_SECURE : 0) | WINHTTP_FLAG_REFRESH);
        if (!request) fail(GetLastError());
        DWORD_PTR self = reinterpret_cast<DWORD_PTR>(this);
        constexpr DWORD wanted = WINHTTP_CALLBACK_FLAG_ALL_COMPLETIONS | WINHTTP_CALLBACK_FLAG_HANDLES | WINHTTP_CALLBACK_FLAG_SECURE_FAILURE;
        if (!WinHttpSetOption(request, WINHTTP_OPTION_CONTEXT_VALUE, &self, sizeof(self)) || WinHttpSetStatusCallback(request, notify, wanted, 0) == WINHTTP_INVALID_STATUS_CALLBACK) {
            const auto code = GetLastError();
            WinHttpCloseHandle(request);
            fail(code);
        }
        request_ = request;
        DWORD off = WINHTTP_DISABLE_REDIRECTS | WINHTTP_DISABLE_COOKIES | WINHTTP_DISABLE_AUTHENTICATION;
        need(WinHttpSetOption(request_, WINHTTP_OPTION_DISABLE_FEATURE, &off, sizeof(off)));
        DWORD level = WINHTTP_AUTOLOGON_SECURITY_LEVEL_HIGH;
        need(WinHttpSetOption(request_, WINHTTP_OPTION_AUTOLOGON_POLICY, &level, sizeof(level)));
    }

    void unpack() {
        DWORD kinds = WINHTTP_DECOMPRESSION_FLAG_ALL;
        WinHttpSetOption(request_, WINHTTP_OPTION_DECOMPRESSION, &kinds, sizeof(kinds));
    }

    void add(const std::wstring& line) { need(WinHttpAddRequestHeaders(request_, line.c_str(), static_cast<DWORD>(line.size()), WINHTTP_ADDREQ_FLAG_ADD)); }

    void send(std::string& body) {
        begin();
        const auto size = static_cast<DWORD>(body.size());
        need(WinHttpSendRequest(request_, WINHTTP_NO_ADDITIONAL_HEADERS, 0, size ? body.data() : WINHTTP_NO_REQUEST_DATA, size, size, reinterpret_cast<DWORD_PTR>(this)));
        wait();
        begin();
        need(WinHttpReceiveResponse(request_, nullptr));
        wait();
    }

    DWORD read() {
        begin();
        need(WinHttpReadData(request_, buffer_.data(), static_cast<DWORD>(buffer_.size()), nullptr));
        return wait();
    }

    const char* data() const { return buffer_.data(); }

    std::string text(DWORD query) const {
        DWORD size = 0;
        WinHttpQueryHeaders(request_, query, WINHTTP_HEADER_NAME_BY_INDEX, nullptr, &size, WINHTTP_NO_HEADER_INDEX);
        if (GetLastError() != ERROR_INSUFFICIENT_BUFFER || !size) return {};
        std::wstring value(size / sizeof(wchar_t), L'\0');
        if (!WinHttpQueryHeaders(request_, query, WINHTTP_HEADER_NAME_BY_INDEX, value.data(), &size, WINHTTP_NO_HEADER_INDEX)) return {};
        value.resize(size / sizeof(wchar_t));
        std::string bytes;
        if (std::ranges::all_of(value, [](wchar_t letter) { return letter < 256; })) {
            for (const auto letter : value) bytes += static_cast<char>(letter);
            if (utf8ToWide(bytes)) return bytes;
        }
        return wideToUtf8(value).value_or("");
    }

    int status() const {
        DWORD value = 0, size = sizeof(value);
        WinHttpQueryHeaders(request_, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &value, &size, WINHTTP_NO_HEADER_INDEX);
        return static_cast<int>(value);
    }

    std::string version() const {
        DWORD value = 0, size = sizeof(value);
        if (WinHttpQueryOption(request_, WINHTTP_OPTION_HTTP_PROTOCOL_USED, &value, &size) && value & WINHTTP_PROTOCOL_FLAG_HTTP2) return "HTTP/2";
        return text(WINHTTP_QUERY_VERSION);
    }

private:
    static void CALLBACK notify(HINTERNET, DWORD_PTR context, DWORD status, void* information, DWORD size) {
        auto* self = reinterpret_cast<Exchange*>(context);
        if (!self) return;
        const std::lock_guard lock(self->mutex_);
        switch (status) {
        case WINHTTP_CALLBACK_STATUS_SENDREQUEST_COMPLETE:
        case WINHTTP_CALLBACK_STATUS_HEADERS_AVAILABLE:
            self->ready_ = true;
            break;
        case WINHTTP_CALLBACK_STATUS_READ_COMPLETE:
            self->count_ = size;
            self->ready_ = true;
            break;
        case WINHTTP_CALLBACK_STATUS_SECURE_FAILURE:
            self->secure_ = *static_cast<DWORD*>(information);
            break;
        case WINHTTP_CALLBACK_STATUS_REQUEST_ERROR:
            self->error_ = static_cast<WINHTTP_ASYNC_RESULT*>(information)->dwError;
            self->ready_ = true;
            break;
        case WINHTTP_CALLBACK_STATUS_HANDLE_CLOSING:
            self->closed_ = true;
            break;
        default:
            return;
        }
        self->changed_.notify_all();
    }

    static void need(BOOL good) { if (!good) fail(GetLastError()); }

    void begin() {
        const std::lock_guard lock(mutex_);
        ready_ = false;
        count_ = error_ = 0;
    }

    DWORD wait() {
        std::unique_lock lock(mutex_);
        while (!ready_) {
            web::stopIfAsked(call_);
            if (Clock::now() >= end_) throw web::ToolError("error.timeout");
            changed_.wait_for(lock, 50ms);
        }
        if (error_) fail(error_, secure_);
        return count_;
    }

    web::Call& call_;
    Clock::time_point end_;
    std::vector<char> buffer_;
    HINTERNET request_ = nullptr;
    std::mutex mutex_;
    std::condition_variable changed_;
    bool ready_ = false, closed_ = false;
    DWORD count_ = 0, error_ = 0, secure_ = 0;
};

bool token(std::string_view text) {
    return !text.empty() && std::ranges::all_of(text, [](unsigned char letter) {
        return letter > 32 && letter < 127 && std::string_view("()<>@,;:\\\"/[]?={}").find(static_cast<char>(letter)) == std::string_view::npos;
    });
}

std::vector<Header> headersOf(const Json& input) {
    std::vector<Header> result;
    for (const auto& item : input["headers"].asArray()) {
        Header header{item["name"].asString(), item["value"].asString()};
        if (!token(header.name)) throw web::ToolError("error.header", header.name);
        if (header.value.size() > 16384 || std::ranges::any_of(header.value, [](unsigned char letter) { return (letter < 32 && letter != '\t') || letter > 126; })) throw web::ToolError("error.header_value", header.name);
        const auto name = asciiLower(header.name);
        if (name == "content-length" || name == "transfer-encoding" || name == "connection" || name == "upgrade" || name == "expect") throw web::ToolError("error.header_own", header.name);
        result.push_back(std::move(header));
    }
    if (result.size() > maxHeaders) throw web::ToolError("tools.error.too_large");
    return result;
}

Address readAddress(const std::wstring& text) {
    URL_COMPONENTS parts{};
    parts.dwStructSize = sizeof(parts);
    parts.dwHostNameLength = parts.dwUrlPathLength = parts.dwExtraInfoLength = parts.dwUserNameLength = parts.dwPasswordLength = static_cast<DWORD>(-1);
    if (text.empty() || text.size() > 16384 || std::ranges::any_of(text, [](wchar_t letter) { return letter <= 32 || letter > 126; }) || !WinHttpCrackUrl(text.c_str(), static_cast<DWORD>(text.size()), 0, &parts) || !parts.dwHostNameLength
        || (parts.nScheme != INTERNET_SCHEME_HTTP && parts.nScheme != INTERNET_SCHEME_HTTPS)) throw web::ToolError("error.address");
    if (parts.dwUserNameLength || parts.dwPasswordLength) throw web::ToolError("error.credentials");
    std::wstring path(parts.lpszUrlPath, parts.dwUrlPathLength);
    path.append(parts.lpszExtraInfo, parts.dwExtraInfoLength);
    path.resize(std::min(path.find(L'#'), path.size()));
    if (!path.starts_with(L'/')) path.insert(0, L"/");
    return {std::wstring(parts.lpszHostName, parts.dwHostNameLength), path, parts.nPort, parts.nScheme == INTERNET_SCHEME_HTTPS};
}

std::wstring combine(const std::wstring& base, std::string_view location) {
    std::string clean;
    for (const unsigned char letter : location) {
        if (letter > 32 && letter < 127) clean += static_cast<char>(letter);
        else {
            constexpr std::string_view digits = "0123456789ABCDEF";
            clean += '%';
            clean += digits[letter >> 4];
            clean += digits[letter & 15];
        }
    }
    const auto relative = utf8ToWide(clean).value_or(L"");
    if (relative.empty()) return {};
    const auto scheme = base.find(L"://"), root = base.find_first_of(L"/?#", scheme + 3);
    const auto first = relative.find_first_of(L":/?#");
    if (first != relative.npos && relative[first] == L':') return relative;
    if (relative.starts_with(L"//")) return base.substr(0, scheme + 1) + relative;
    const auto site = base.substr(0, root);
    if (relative.starts_with(L'/')) return site + relative;
    auto path = root == base.npos ? std::wstring() : base.substr(root);
    path.resize(std::min(path.find(L'#'), path.size()));
    if (relative.starts_with(L'#')) return site + path;
    path.resize(std::min(path.find(L'?'), path.size()));
    if (relative.starts_with(L'?')) return site + path + relative;
    path.resize(path.rfind(L'/') == path.npos ? 0 : path.rfind(L'/'));
    std::wstring rest = relative.substr(0, relative.find_first_of(L"?#"));
    const std::wstring tail = relative.substr(rest.size());
    std::wstring joined = path + L"/" + rest, result;
    for (std::size_t at = 0; at < joined.size();) {
        const auto end = std::min(joined.find(L'/', at + 1), joined.size());
        const auto part = joined.substr(at, end - at);
        const bool last = end == joined.size();
        if (part == L"/..") { result.resize(result.rfind(L'/') == result.npos ? 0 : result.rfind(L'/')); if (last) result += L'/'; }
        else if (part == L"/.") { if (last) result += L'/'; }
        else result += part;
        at = end;
    }
    return site + result + tail;
}

std::string encoded(const std::vector<char>& bytes) {
    if (bytes.empty()) return {};
    DWORD size = 0;
    const auto* data = reinterpret_cast<const BYTE*>(bytes.data());
    if (!CryptBinaryToStringA(data, static_cast<DWORD>(bytes.size()), CRYPT_STRING_BASE64 | CRYPT_STRING_NOCRLF, nullptr, &size)) throw web::ToolError("tools.error.failed");
    std::string text(size, '\0');
    if (!CryptBinaryToStringA(data, static_cast<DWORD>(bytes.size()), CRYPT_STRING_BASE64 | CRYPT_STRING_NOCRLF, text.data(), &size)) throw web::ToolError("tools.error.failed");
    text.resize(size);
    return text;
}

struct Request {
    std::string method, body;
    std::vector<Header> headers;
};

Answer perform(HINTERNET session, const Address& address, Request& request, web::Call& call, Clock::time_point end) {
    const auto began = Clock::now();
    const Handle connection(WinHttpConnect(session, address.host.c_str(), address.port, 0));
    if (!connection.value) fail(GetLastError());
    Exchange exchange(call, end);
    exchange.open(connection.value, utf8ToWide(request.method).value_or(L"GET"), address);
    bool own = false;
    for (const auto& header : request.headers) {
        exchange.add(utf8ToWide(header.name + ": " + header.value).value_or(L""));
        own |= asciiLower(header.name) == "accept-encoding";
    }
    if (!own) exchange.unpack();
    exchange.send(request.body);
    Answer answer;
    answer.waited = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - began).count();
    answer.status = exchange.status();
    answer.reason = exchange.text(WINHTTP_QUERY_STATUS_TEXT);
    answer.version = exchange.version();
    answer.headers = exchange.text(WINHTTP_QUERY_RAW_HEADERS_CRLF);
    answer.location = exchange.text(WINHTTP_QUERY_LOCATION);
    auto reported = Clock::now();
    while (const auto count = exchange.read()) {
        const auto room = maxBody - answer.body.size();
        answer.body.insert(answer.body.end(), exchange.data(), exchange.data() + std::min<std::size_t>(count, room));
        if (count > room) { answer.truncated = true; break; }
        if (call.progress && Clock::now() - reported > 200ms) {
            reported = Clock::now();
            call.progress(Json::Object{{"received", answer.body.size()}});
        }
    }
    return answer;
}

Json send(const Json& input, web::Call& call) {
    Request request{input["method"].asString(), input["body"].asString(), headersOf(input)};
    if (!token(request.method) || request.method.size() > 20 || asciiLower(request.method) == "connect") throw web::ToolError("error.method");
    if (request.body.size() > maxBody) throw web::ToolError("tools.error.too_large");
    const auto seconds = std::clamp<std::int64_t>(input["timeout"].asInt(30), 1, 600);
    const bool follow = input["follow"].asBool(true);
    auto url = utf8ToWide(input["url"].asString()).value_or(L"");
    auto address = readAddress(url);
    const Handle session(WinHttpOpen(L"MultiTool", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, WINHTTP_FLAG_ASYNC));
    if (!session.value) fail(GetLastError());
    const auto limit = static_cast<int>(seconds * 1000);
    WinHttpSetTimeouts(session.value, limit, limit, limit, limit);
    DWORD newer = WINHTTP_PROTOCOL_FLAG_HTTP2;
    WinHttpSetOption(session.value, WINHTTP_OPTION_ENABLE_HTTP_PROTOCOL, &newer, sizeof(newer));
    DWORD protocols = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2 | WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_3;
    if (!WinHttpSetOption(session.value, WINHTTP_OPTION_SECURE_PROTOCOLS, &protocols, sizeof(protocols))) {
        protocols = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2;
        WinHttpSetOption(session.value, WINHTTP_OPTION_SECURE_PROTOCOLS, &protocols, sizeof(protocols));
    }
    const auto start = Clock::now(), end = start + std::chrono::seconds(seconds);
    Json::Array hops;
    std::string stopped;
    for (;;) {
        web::stopIfAsked(call);
        auto answer = perform(session.value, address, request, call, end);
        const bool redirect = answer.status == 301 || answer.status == 302 || answer.status == 303 || answer.status == 307 || answer.status == 308;
        std::wstring next;
        if (redirect && follow && !answer.location.empty()) {
            if (static_cast<int>(hops.size()) >= maxHops) stopped = "stopped.many";
            else {
                try {
                    next = combine(url, answer.location);
                    const auto to = readAddress(next);
                    const bool same = to.sameSite(address);
                    const bool toGet = answer.status == 303 ? request.method != "HEAD" : request.method == "POST" && (answer.status == 301 || answer.status == 302);
                    if (address.secure && !to.secure) stopped = "stopped.plain";
                    else if (!same && !toGet && !request.body.empty()) stopped = "stopped.body";
                    else {
                        if (toGet) {
                            request.method = "GET";
                            request.body.clear();
                            std::erase_if(request.headers, [](const Header& header) { return asciiLower(header.name).starts_with("content-"); });
                        }
                        if (!same) std::erase_if(request.headers, [](const Header& header) {
                            const auto name = asciiLower(header.name);
                            return name != "accept" && name != "accept-language" && name != "accept-encoding" && name != "user-agent" && name != "content-type";
                        });
                        hops.emplace_back(Json::Object{{"status", answer.status}, {"url", wideToUtf8(url).value_or("")}, {"ms", answer.waited}, {"cut", !same}});
                        url = next;
                        address = to;
                        continue;
                    }
                } catch (const web::ToolError&) {
                    stopped = "stopped.address";
                }
            }
        }
        const auto total = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - start).count();
        return Json::Object{{"status", answer.status}, {"reason", answer.reason}, {"version", answer.version}, {"url", wideToUtf8(url).value_or("")}, {"headers", answer.headers}, {"body", encoded(answer.body)}, {"size", answer.body.size()},
            {"truncated", answer.truncated}, {"waited", answer.waited}, {"total", total}, {"hops", std::move(hops)}, {"stopped", stopped}};
    }
}

}

void addHttp(web::Module& module) { module.operations["dev.http.send"] = send; }

}
