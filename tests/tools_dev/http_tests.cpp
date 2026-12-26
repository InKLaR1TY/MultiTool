#include <winsock2.h>
#include <ws2tcpip.h>

#include "test.h"
#include "web/module.h"

#include <atomic>
#include <chrono>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>

namespace mt::dev { web::Module module(); }

using namespace mt;
using namespace std::chrono_literals;

namespace {

class Stub {
public:
    using Reply = std::function<std::string(const std::string&)>;

    explicit Stub(Reply reply) : reply_(std::move(reply)) {
        WSADATA data{};
        MT_CHECK(WSAStartup(MAKEWORD(2, 2), &data) == 0);
        listener_ = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        sockaddr_in place{};
        place.sin_family = AF_INET;
        place.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        MT_CHECK(bind(listener_, reinterpret_cast<const sockaddr*>(&place), sizeof(place)) == 0 && listen(listener_, 8) == 0);
        int size = sizeof(place);
        getsockname(listener_, reinterpret_cast<sockaddr*>(&place), &size);
        port = ntohs(place.sin_port);
        thread_ = std::jthread([this] { serve(); });
    }
    ~Stub() {
        stop_ = true;
        thread_.join();
        closesocket(listener_);
        WSACleanup();
    }

    std::string url(const std::string& path = "/") const { return "http://127.0.0.1:" + std::to_string(port) + path; }
    std::vector<std::string> requests() { const std::lock_guard lock(mutex_); return requests_; }

    int port = 0;

private:
    static bool ready(SOCKET socket) {
        WSAPOLLFD item{socket, POLLIN, 0};
        return WSAPoll(&item, 1, 50) > 0;
    }

    void serve() {
        while (!stop_) {
            if (!ready(listener_)) continue;
            const auto client = accept(listener_, nullptr, nullptr);
            std::string text;
            char part[4096];
            for (;;) {
                if (stop_) break;
                const auto end = text.find("\r\n\r\n");
                if (end != text.npos) {
                    const auto at = text.find("Content-Length: ");
                    if (at == text.npos || text.size() >= end + 4 + std::stoul(text.substr(at + 16))) break;
                }
                if (!ready(client)) continue;
                const int count = recv(client, part, sizeof(part), 0);
                if (count <= 0) break;
                text.append(part, static_cast<std::size_t>(count));
            }
            {
                const std::lock_guard lock(mutex_);
                requests_.push_back(text);
            }
            const auto answer = reply_(text);
            if (answer.empty()) while (!stop_) { if (ready(client) && recv(client, part, sizeof(part), 0) <= 0) break; }
            for (std::size_t at = 0; at < answer.size();) {
                const int count = ::send(client, answer.data() + at, static_cast<int>(std::min<std::size_t>(answer.size() - at, 1 << 20)), 0);
                if (count <= 0) break;
                at += static_cast<std::size_t>(count);
            }
            closesocket(client);
        }
    }

    Reply reply_;
    SOCKET listener_ = INVALID_SOCKET;
    std::atomic<bool> stop_ = false;
    std::mutex mutex_;
    std::vector<std::string> requests_;
    std::jthread thread_;
};

std::string ok(const std::string& body, const std::string& headers = {}) { return "HTTP/1.1 200 OK\r\nConnection: close\r\nContent-Length: " + std::to_string(body.size()) + "\r\n" + headers + "\r\n" + body; }
std::string moved(int status, const std::string& to) { return "HTTP/1.1 " + std::to_string(status) + " Moved\r\nConnection: close\r\nContent-Length: 0\r\nLocation: " + to + "\r\n\r\n"; }

Json run(Json::Object input, web::Call call = {}) {
    if (!Json(input).find("method")) input.emplace_back("method", "GET");
    return dev::module().operations.at("dev.http.send")(Json(std::move(input)), call);
}

std::string failure(Json::Object input, web::Call call = {}) {
    try { run(std::move(input), std::move(call)); } catch (const web::ToolError& error) { return error.key; }
    return {};
}

Json header(const char* name, const char* value) { return Json::Object{{"name", name}, {"value", value}}; }

}

MT_TEST(http_sends_a_request_and_reads_the_answer) {
    Stub stub([](const std::string&) { return ok("{\"a\":1}", "Content-Type: application/json\r\nSet-Cookie: x=1\r\nSet-Cookie: y=2\r\n"); });
    const auto answer = run({{"method", "POST"}, {"url", stub.url("/api?q=1#top")}, {"headers", Json::Array{header("X-One", "1"), header("Content-Type", "text/plain")}}, {"body", "привет"}});
    MT_EQ(answer["status"].asInt(), 200);
    MT_EQ(answer["reason"].asString(), "OK");
    MT_EQ(answer["version"].asString(), "HTTP/1.1");
    MT_EQ(answer["body"].asString(), "eyJhIjoxfQ==");
    MT_EQ(answer["size"].asInt(), 7);
    const auto& headers = answer["headers"].asString();
    MT_CHECK(headers.find("Set-Cookie: x=1\r\nSet-Cookie: y=2") != headers.npos);
    const auto sent = stub.requests().at(0);
    MT_CHECK(sent.starts_with("POST /api?q=1 HTTP/1.1\r\n") && sent.find("X-One: 1\r\n") != sent.npos && sent.find("Content-Type: text/plain\r\n") != sent.npos && sent.ends_with("\r\n\r\nпривет"));
    MT_CHECK(sent.find("User-Agent: MultiTool\r\n") != sent.npos);
}

MT_TEST(http_follows_redirects_without_giving_secrets_away) {
    Stub other([](const std::string&) { return ok("end"); });
    Stub stub([&](const std::string& request) {
        if (request.starts_with("POST /start")) return moved(302, "next/../two?x=1");
        if (request.starts_with("GET /two")) return moved(301, other.url("/last"));
        if (const auto at = request.find(" /r3"); at < 10) return moved(std::stoi(request.substr(at + 3, 3)), other.url("/last"));
        if (request.starts_with("PUT /near")) return moved(302, "/done");
        if (request.starts_with("PUT /done")) return ok("done");
        if (request.starts_with("POST /keep")) return moved(307, other.url("/last"));
        return moved(302, "/loop");
    });
    const auto secret = Json::Array{header("Authorization", "Bearer abc"), header("Cookie", "id=1"), header("X-Api-Key", "k"), header("Accept", "text/plain")};
    const auto answer = run({{"method", "POST"}, {"url", stub.url("/start")}, {"headers", secret}, {"body", "secret"}});
    MT_EQ(answer["body"].asString(), "ZW5k");
    MT_EQ(answer["url"].asString(), other.url("/last"));
    MT_EQ(answer["hops"].asArray().size(), 2u);
    MT_CHECK(!answer["hops"].asArray()[0]["cut"].asBool() && answer["hops"].asArray()[1]["cut"].asBool());
    MT_CHECK(stub.requests().at(1).find("Bearer abc") != std::string::npos);
    const auto last = other.requests().at(0);
    MT_CHECK(last.find("abc") == last.npos && last.find("id=1") == last.npos && last.find("Api-Key") == last.npos && last.find("Accept: text/plain") != last.npos && last.find("secret") == last.npos);

    const auto kept = run({{"method", "POST"}, {"url", stub.url("/keep")}, {"body", "secret"}});
    MT_CHECK(kept["status"].asInt() == 307 && kept["stopped"].asString() == "stopped.body");
    for (const auto* method : {"PUT", "PATCH", "DELETE"}) for (const auto* path : {"/r301", "/r302", "/r307"}) {
        const auto held = run({{"method", method}, {"url", stub.url(path)}, {"body", "secret"}});
        MT_CHECK(held["stopped"].asString() == "stopped.body" && held["hops"].asArray().empty());
    }
    MT_EQ(other.requests().size(), 1u);
    for (const auto* method : {"PUT", "DELETE", "POST"}) MT_EQ(run({{"method", method}, {"url", stub.url("/r303")}, {"body", "secret"}})["body"].asString(), "ZW5k");
    for (const auto& request : other.requests()) MT_CHECK(request.starts_with("GET /last") && request.find("secret") == request.npos);
    MT_EQ(run({{"method", "PUT"}, {"url", stub.url("/near")}, {"body", "kept"}})["hops"].asArray().size(), 1u);
    MT_CHECK(stub.requests().back().starts_with("PUT /done") && stub.requests().back().ends_with("kept"));
    const auto loop = run({{"url", stub.url("/loop")}});
    MT_CHECK(loop["stopped"].asString() == "stopped.many" && loop["hops"].asArray().size() == 10);
    const auto still = run({{"url", stub.url("/loop")}, {"follow", false}});
    MT_CHECK(still["status"].asInt() == 302 && still["hops"].asArray().empty());
}

MT_TEST(http_stops_at_the_size_limit) {
    const std::string big(20 * 1024 * 1024 + 5, 'a');
    Stub stub([&](const std::string&) { return ok(big); });
    const auto answer = run({{"url", stub.url()}});
    MT_CHECK(answer["truncated"].asBool() && answer["size"].asInt() == 20 * 1024 * 1024);
}

MT_TEST(http_can_be_stopped_and_has_a_timeout) {
    Stub stub([](const std::string&) { return std::string(); });
    auto start = std::chrono::steady_clock::now();
    MT_EQ(failure({{"url", stub.url()}, {"timeout", 1}}), "error.timeout");
    MT_CHECK(std::chrono::steady_clock::now() - start < 3s);
    std::stop_source source;
    web::Call call;
    call.stop = source.get_token();
    std::jthread later([&] { std::this_thread::sleep_for(200ms); source.request_stop(); });
    start = std::chrono::steady_clock::now();
    MT_EQ(failure({{"url", stub.url()}, {"timeout", 30}}, call), "tools.error.cancelled");
    MT_CHECK(std::chrono::steady_clock::now() - start < 2s);
}

MT_TEST(http_refuses_wrong_input) {
    for (const auto* url : {"", "ftp://a.b/", "file:///c:/a", "http://", "http://a b/", "a.b", "http://127.0.0.1:99999/"}) MT_EQ(failure({{"url", url}}), "error.address");
    MT_EQ(failure({{"url", "http://user:pass@127.0.0.1/"}}), "error.credentials");
    MT_EQ(failure({{"url", "http://127.0.0.1/"}, {"method", "GET /"}}), "error.method");
    MT_EQ(failure({{"url", "http://127.0.0.1/"}, {"method", "CONNECT"}}), "error.method");
    MT_EQ(failure({{"url", "http://127.0.0.1/"}, {"headers", Json::Array{header("A B", "1")}}}), "error.header");
    MT_EQ(failure({{"url", "http://127.0.0.1/"}, {"headers", Json::Array{header("A", "1\r\nB: 2")}}}), "error.header_value");
    MT_EQ(failure({{"url", "http://127.0.0.1/"}, {"headers", Json::Array{header("Content-Length", "5")}}}), "error.header_own");
    int port = 0;
    { Stub gone([](const std::string&) { return std::string(); }); port = gone.port; }
    MT_EQ(failure({{"url", "http://127.0.0.1:" + std::to_string(port) + "/"}, {"timeout", 10}}), "error.connect");
}
