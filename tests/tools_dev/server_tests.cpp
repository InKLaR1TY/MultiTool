#include <winsock2.h>
#include <ws2tcpip.h>

#include "shared/strings.h"
#include "test.h"
#include "tools/dev/http_files.h"
#include "web/module.h"

#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <future>
#include <mutex>
#include <thread>

namespace mt::dev { web::Module module(); }

using namespace mt;
using namespace std::chrono_literals;

namespace {

struct Folder {
    std::filesystem::path path = std::filesystem::temp_directory_path() / (L"mt-server-" + std::to_wstring(GetCurrentProcessId()));
    std::filesystem::path site = path / L"site";
    Folder() {
        std::filesystem::create_directories(site / L"папка имя");
        std::filesystem::create_directories(site / L"page");
        put(path / L"secret.txt", "secret");
        put(site / L"a.txt", "0123456789");
        put(site / L"папка имя" / L"ф&1.txt", "x");
        put(site / L"page" / L"index.html", "<p>привет");
        put(site / L".env", "KEY=1");
        put(site / L"long file name for short.txt", "short");
        put(site / L"hidden.txt", "hidden");
        put(site / L"empty.bin", "");
        put(site / L"ads.txt", "ads");
        put(site / L"ads.txt:stream", "stream");
        SetFileAttributesW((site / L"hidden.txt").c_str(), FILE_ATTRIBUTE_HIDDEN);
    }
    ~Folder() { std::error_code error; std::filesystem::remove_all(path, error); }
    static void put(const std::filesystem::path& file, const std::string& text) { std::ofstream(file, std::ios::binary) << text; }
};

struct Server {
    std::stop_source stop;
    std::mutex mutex;
    std::vector<Json> events;
    std::promise<int> started;
    std::string error;
    std::jthread thread;
    int port = 0;

    explicit Server(const std::filesystem::path& folder, bool listing = true, int wanted = 0) {
        auto ready = started.get_future();
        thread = std::jthread([this, folder, listing, wanted] {
            web::Call call;
            call.stop = stop.get_token();
            call.progress = [this](Json data) {
                if (data["port"].isInt()) started.set_value(static_cast<int>(data["port"].asInt()));
                const std::lock_guard lock(mutex);
                events.push_back(std::move(data));
            };
            try {
                dev::module().operations.at("dev.server.run")(Json::Object{{"folder", wideToUtf8(folder.native()).value()}, {"port", wanted}, {"lan", false}, {"listing", listing}}, call);
            } catch (const web::ToolError& failure) {
                error = failure.key;
                started.set_value(0);
            }
        });
        port = ready.get();
    }
    ~Server() { finish(); }
    void finish() { stop.request_stop(); if (thread.joinable()) thread.join(); }
};

SOCKET connectTo(int port) {
    static const bool ready = [] { WSADATA data{}; return WSAStartup(MAKEWORD(2, 2), &data) == 0; }();
    MT_CHECK(ready);
    const auto socket = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    sockaddr_in place{};
    place.sin_family = AF_INET;
    place.sin_port = htons(static_cast<u_short>(port));
    place.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    MT_CHECK(connect(socket, reinterpret_cast<const sockaddr*>(&place), sizeof(place)) == 0);
    return socket;
}

std::string raw(int port, const std::string& text) {
    const auto socket = connectTo(port);
    send(socket, text.data(), static_cast<int>(text.size()), 0);
    std::string answer;
    char part[4096];
    for (int count = 0; (count = recv(socket, part, sizeof(part), 0)) > 0;) answer.append(part, static_cast<std::size_t>(count));
    closesocket(socket);
    return answer;
}

std::string ask(int port, const std::string& target, const std::string& headers = {}, const std::string& method = "GET") {
    return raw(port, method + " " + target + " HTTP/1.1\r\nHost: 127.0.0.1:" + std::to_string(port) + "\r\n" + headers + "\r\n");
}

int status(const std::string& answer) { return answer.size() > 12 ? std::stoi(answer.substr(9, 3)) : 0; }
std::string body(const std::string& answer) { const auto at = answer.find("\r\n\r\n"); return at == answer.npos ? "" : answer.substr(at + 4); }

}

MT_TEST(server_gives_files_and_folders) {
    const Folder folder;
    Server server(folder.site);
    const auto file = ask(server.port, "/a.txt?token=abc");
    MT_EQ(status(file), 200);
    MT_EQ(body(file), "0123456789");
    MT_CHECK(file.find("Content-Type: text/plain; charset=utf-8\r\n") != file.npos && file.find("Content-Length: 10\r\n") != file.npos);
    const auto head = ask(server.port, "/a.txt", {}, "HEAD");
    MT_CHECK(status(head) == 200 && body(head).empty() && head.find("Content-Length: 10\r\n") != head.npos);
    MT_EQ(body(ask(server.port, "/A.TXT")), "0123456789");
    MT_EQ(status(ask(server.port, "/empty.bin")), 200);
    const auto moved = ask(server.port, "/%D0%BF%D0%B0%D0%BF%D0%BA%D0%B0%20%D0%B8%D0%BC%D1%8F");
    MT_CHECK(status(moved) == 301 && moved.find("Location: /%D0%BF%D0%B0%D0%BF%D0%BA%D0%B0%20%D0%B8%D0%BC%D1%8F/\r\n") != moved.npos);
    const auto inner = ask(server.port, "/%D0%BF%D0%B0%D0%BF%D0%BA%D0%B0%20%D0%B8%D0%BC%D1%8F/");
    MT_CHECK(inner.find("href=\"./%D1%84&amp;1.txt\">ф&amp;1.txt</a>") != inner.npos && inner.find("href=\"../\"") != inner.npos);
    MT_CHECK(body(ask(server.port, "/page/")) == "<p>привет");
    const auto list = body(ask(server.port, "/"));
    MT_CHECK(list.find("a.txt") != list.npos && list.find(".env") == list.npos && list.find("hidden.txt") == list.npos && list.find("href=\"../\"") == list.npos);
    server.finish();
    std::vector<Json> lines;
    for (const auto& event : server.events) for (const auto& line : event["log"].asArray()) lines.push_back(line);
    MT_EQ(lines.size(), 8u);
    MT_EQ(lines[0]["path"].asString(), "/a.txt");
    MT_CHECK(lines[0]["status"].asInt() == 200 && lines[0]["bytes"].asInt() == 10 && lines[0]["client"].asString() == "127.0.0.1");
}

MT_TEST(server_gives_ranges_and_checks_versions) {
    const Folder folder;
    Server server(folder.site);
    const auto part = ask(server.port, "/a.txt", "Range: bytes=2-4\r\n");
    MT_CHECK(status(part) == 206 && body(part) == "234" && part.find("Content-Range: bytes 2-4/10\r\n") != part.npos);
    MT_EQ(body(ask(server.port, "/a.txt", "Range: bytes=7-\r\n")), "789");
    MT_EQ(body(ask(server.port, "/a.txt", "Range: bytes=-3\r\n")), "789");
    MT_EQ(body(ask(server.port, "/a.txt", "Range: bytes=8-99\r\n")), "89");
    const auto wrong = ask(server.port, "/a.txt", "Range: bytes=10-\r\n");
    MT_CHECK(status(wrong) == 416 && wrong.find("Content-Range: bytes */10\r\n") != wrong.npos);
    MT_EQ(status(ask(server.port, "/a.txt", "Range: bytes=1-2,4-5\r\n")), 200);
    MT_EQ(status(ask(server.port, "/a.txt", "Range: bytes=1-2\r\nIf-Range: \"old\"\r\n")), 200);
    const auto at = part.find("ETag: ") + 6;
    const auto tag = part.substr(at, part.find("\r\n", at) - at);
    MT_EQ(status(ask(server.port, "/a.txt", "If-None-Match: " + tag + "\r\n")), 304);
    MT_EQ(status(ask(server.port, "/a.txt", "Range: bytes=1-2\r\nIf-Range: " + tag + "\r\n")), 206);
}

MT_TEST(server_does_not_leave_the_folder) {
    const Folder folder;
    std::error_code error;
    std::filesystem::create_directory_symlink(folder.path, folder.site / L"link", error);
    const auto junction = folder.site / L"junction";
    const auto command = L"cmd.exe /d /c mklink /J \"" + junction.native() + L"\" \"" + folder.path.native() + L"\"";
    std::wstring line = command;
    STARTUPINFOW startup{sizeof(startup)};
    PROCESS_INFORMATION process{};
    MT_CHECK(CreateProcessW(nullptr, line.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &startup, &process));
    WaitForSingleObject(process.hProcess, 10000);
    CloseHandle(process.hProcess);
    CloseHandle(process.hThread);
    MT_CHECK(std::filesystem::exists(junction / L"secret.txt"));
    Server server(folder.site);
    for (const auto* target : {"/../secret.txt", "/%2e%2e/secret.txt", "/..%2fsecret.txt", "/..%5csecret.txt", "/page/../../secret.txt", "/link/secret.txt", "/junction/secret.txt", "/junction/", "/ads.txt:stream", "/ads.txt::$DATA",
             "/a.txt.", "/a.txt%20", "/a.txt/", "/NUL", "/con.txt", "/com1", "/.env", "/hidden.txt", "//a.txt", "/%00", "/a.txt%00", "/%ff", "/%zz", "/C:/Windows/win.ini", "/none", "/*"})
        if (const auto code = status(ask(server.port, target)); code != 404) MT_CHECK(std::string(target) + " " + std::to_string(code) == "");
    std::wstring brief(512, L'\0');
    const auto size = GetShortPathNameW((folder.site / L"long file name for short.txt").c_str(), brief.data(), 512);
    brief.resize(size);
    const auto name = wideToUtf8(std::filesystem::path(brief).filename().native()).value();
    if (name.find('~') != name.npos) MT_EQ(status(ask(server.port, "/" + name)), 404);
    const auto list = body(ask(server.port, "/"));
    MT_CHECK(list.find("junction") == list.npos && list.find("link") == list.npos);
    std::filesystem::remove(junction, error);
}

MT_TEST(server_refuses_bad_requests) {
    const Folder folder;
    Server server(folder.site, false);
    MT_EQ(status(ask(server.port, "/a.txt", {}, "POST")), 405);
    MT_EQ(status(ask(server.port, "/")), 403);
    MT_EQ(status(raw(server.port, "GET /a.txt HTTP/1.1\r\nHost: evil.example\r\n\r\n")), 421);
    MT_EQ(status(raw(server.port, "GET /a.txt HTTP/1.1\r\nHost: 192.168.1.5\r\n\r\n")), 421);
    MT_EQ(status(raw(server.port, "GET /a.txt HTTP/1.1\r\n\r\n")), 400);
    MT_EQ(status(raw(server.port, "GET /a.txt HTTP/1.1\r\nHost: localhost\r\nHost: localhost\r\n\r\n")), 400);
    MT_EQ(status(raw(server.port, "GET http://localhost/a.txt HTTP/1.1\r\nHost: localhost\r\n\r\n")), 400);
    MT_EQ(status(raw(server.port, "GET /a.txt HTTP/1.0\r\n\r\n")), 200);
    MT_EQ(status(raw(server.port, "nonsense\r\n\r\n")), 400);
    MT_EQ(status(ask(server.port, "/a.txt", "X: " + std::string(17000, 'a') + "\r\n")), 431);
    Server second(folder.site, true, server.port);
    MT_EQ(second.error, "error.busy");
    const auto windows = std::filesystem::path(L"C:\\Windows");
    for (const auto& path : {folder.site / L"none", folder.site / L"a.txt", std::filesystem::path(L"C:\\"), windows, windows / L"System32", std::filesystem::path(L"\\\\localhost\\c$\\none"), std::filesystem::path(L"site")}) {
        Server refused(path);
        MT_CHECK(refused.error == "error.folder" || refused.error == "tools.error.path");
    }
}

MT_TEST(server_stops_at_once_with_open_connections) {
    const Folder folder;
    Folder::put(folder.site / L"big.bin", std::string(30'000'000, 'b'));
    Server server(folder.site);
    std::vector<SOCKET> open;
    for (int i = 0; i < 6; ++i) open.push_back(connectTo(server.port));
    const std::string request = "GET /big.bin HTTP/1.1\r\nHost: localhost\r\n\r\n";
    send(open[0], request.data(), static_cast<int>(request.size()), 0);
    send(open[1], "GET /", 5, 0);
    MT_EQ(status(ask(server.port, "/a.txt")), 200);
    const auto start = std::chrono::steady_clock::now();
    server.finish();
    MT_CHECK(std::chrono::steady_clock::now() - start < 2s);
    for (const auto socket : open) closesocket(socket);
}

MT_TEST(server_rests_after_broken_connections) {
    const Folder folder;
    Server server(folder.site);
    for (int i = 0; i < 6; ++i) {
        const auto socket = connectTo(server.port);
        send(socket, "GET / HT", 8, 0);
        std::this_thread::sleep_for(50ms);
        const LINGER now{1, 0};
        setsockopt(socket, SOL_SOCKET, SO_LINGER, reinterpret_cast<const char*>(&now), sizeof(now));
        closesocket(socket);
    }
    const auto spent = [] {
        FILETIME created{}, exited{}, kernel{}, user{};
        GetProcessTimes(GetCurrentProcess(), &created, &exited, &kernel, &user);
        return std::chrono::milliseconds((static_cast<std::uint64_t>(kernel.dwLowDateTime) + user.dwLowDateTime) / 10000);
    };
    std::this_thread::sleep_for(300ms);
    const auto before = spent();
    std::this_thread::sleep_for(1500ms);
    MT_CHECK(spent() - before < 300ms);
}

MT_TEST(server_makes_room_when_silent_connections_fill_it) {
    const Folder folder;
    Server server(folder.site);
    std::vector<SOCKET> silent;
    for (int i = 0; i < 60; ++i) silent.push_back(connectTo(server.port));
    const auto start = std::chrono::steady_clock::now();
    MT_EQ(status(ask(server.port, "/a.txt")), 200);
    MT_CHECK(std::chrono::steady_clock::now() - start < 4s);
    for (const auto socket : silent) closesocket(socket);
}

MT_TEST(server_gives_many_files_at_once) {
    const Folder folder;
    const std::string big(3'000'000, 'z');
    Folder::put(folder.site / L"big.bin", big);
    Server server(folder.site);
    std::atomic<int> good = 0;
    {
        std::vector<std::jthread> threads;
        for (int i = 0; i < 60; ++i) threads.emplace_back([&] { if (body(ask(server.port, "/big.bin")) == big) ++good; });
    }
    MT_EQ(good.load(), 60);
}

MT_TEST(server_knows_its_hosts_and_types) {
    using namespace mt::dev;
    MT_CHECK(allowedHost("localhost:80", false, "") && allowedHost("127.0.0.1", false, "") && !allowedHost("192.168.0.2:80", false, "") && !allowedHost("localhost:80x", false, ""));
    MT_CHECK(allowedHost("192.168.0.2:80", true, "pc") && allowedHost("PC", true, "pc") && allowedHost("pc.local:8080", true, "PC"));
    MT_CHECK(!allowedHost("evil.com", true, "pc") && !allowedHost("1.2.3.4.evil.com", true, "pc") && !allowedHost("1.2.3", true, "pc") && !allowedHost("1.2.3.4.5", true, "pc") && !allowedHost("", true, ""));
    MT_EQ(mimeType(L"A.HTML"), "text/html");
    MT_EQ(mimeType(L"a.woff2"), "font/woff2");
    MT_EQ(mimeType(L"a"), "application/octet-stream");
    MT_CHECK(servableName(L"com") && servableName(L"console.txt") && servableName(L".well-known") && !servableName(L"lpt\u00B9.txt") && !servableName(L"nul .txt"));
    MT_EQ(httpDate(116444736000000000ull), "Thu, 01 Jan 1970 00:00:00 GMT");
}
