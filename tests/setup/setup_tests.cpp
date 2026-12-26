#include "setup/digest.h"
#include "setup/exchange.h"
#include "setup/fetch.h"
#include "setup/home.h"
#include "setup/install.h"
#include "setup/programs.h"
#include "shared/paths.h"
#include "shared/win_handle.h"
#include "test.h"

#include <winsock2.h>
#include <windows.h>

#include <cstdio>
#include <thread>

using namespace mt;
using namespace mt::setup;

namespace {

class Place {
public:
    Place() {
        static int sequence = 0;
        path = std::filesystem::temp_directory_path() / (L"mt-setup-тест-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(++sequence));
        std::filesystem::create_directories(path);
    }
    ~Place() {
        std::error_code ignored;
        std::filesystem::remove_all(path, ignored);
    }
    std::filesystem::path path;
};

void put(const std::filesystem::path& file, std::string_view text) { MT_CHECK(writeFileAtomic(file, text)); }
std::string get(const std::filesystem::path& file) { return readFile(file).value_or("<none>"); }

constexpr std::string_view modules = R"({"files":["mt-core.exe","assets"],"groups":[
    {"id":"screen","files":["mt-screen.exe"],"items":["screen.region","screen.scroll"]},
    {"id":"pdf","files":["mt-worker.exe"],"items":[{"id":"pdf.merge","engines":["pdfium"]},{"id":"pdf.repair","engines":["qpdf"]}]}]})";

std::filesystem::path makePackage(const Place& place, std::string_view version, std::string_view mark) {
    const auto source = place.path / L"source";
    std::filesystem::remove_all(source);
    put(source / L"mt-core.exe", std::string("core ") + std::string(mark));
    put(source / L"mt-screen.exe", std::string("screen ") + std::string(mark));
    put(source / L"mt-worker.exe", "worker");
    put(source / L"assets" / L"modules.json", modules);
    put(source / L"assets" / L"defaults" / L"settings.json", R"({"version":1,"language":"ru","autostart":false,"shellMenu":false})");
    put(source / L"engines" / L"pdfium" / L"1" / L"pdfium.dll", std::string(300000, 'p'));
    put(source / L"engines" / L"qpdf" / L"1" / L"qpdf.exe", "qpdf");
    put(source / L"setup" / L"mt-setup.exe", "setup");
    put(place.path / L"head.exe", "MZ this is a program head");
    const auto file = place.path / (L"setup-" + std::wstring(version.begin(), version.end()) + L".exe");
    buildPackage(place.path / L"head.exe", source, version, file);
    return file;
}

class Server {
public:
    explicit Server(std::string body) : body_(std::move(body)) {
        WSADATA data{};
        WSAStartup(MAKEWORD(2, 2), &data);
        listener_ = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        sockaddr_in address{};
        address.sin_family = AF_INET;
        address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        int size = sizeof(address);
        bind(listener_, reinterpret_cast<sockaddr*>(&address), size);
        listen(listener_, 4);
        getsockname(listener_, reinterpret_cast<sockaddr*>(&address), &size);
        port = ntohs(address.sin_port);
        thread_ = std::thread([this] {
            for (;;) {
                const SOCKET client = accept(listener_, nullptr, nullptr);
                if (client == INVALID_SOCKET) return;
                char request[2048];
                const int count = recv(client, request, sizeof(request), 0);
                const bool found = count > 0 && std::string_view(request, static_cast<std::size_t>(count)).starts_with("GET /pack.zip ");
                const auto answer = found ? "HTTP/1.1 200 OK\r\nConnection: close\r\nContent-Length: " + std::to_string(body_.size()) + "\r\n\r\n" + body_
                    : std::string("HTTP/1.1 404 Not Found\r\nConnection: close\r\nContent-Length: 0\r\n\r\n");
                send(client, answer.data(), static_cast<int>(answer.size()), 0);
                shutdown(client, SD_SEND);
                recv(client, request, sizeof(request), 0);
                closesocket(client);
            }
        });
    }
    ~Server() {
        closesocket(listener_);
        thread_.join();
        WSACleanup();
    }
    std::string address(std::string_view name) const { return "http://127.0.0.1:" + std::to_string(port) + "/" + std::string(name); }
    int port = 0;

private:
    std::string body_;
    SOCKET listener_ = INVALID_SOCKET;
    std::thread thread_;
};

std::string failureOf(const std::function<void()>& work) {
    try { work(); } catch (const Failure& failure) { return failure.cancelled ? "cancelled" : failure.key; }
    return {};
}

Plan plan(const std::filesystem::path& folder, ModuleSelection selected) {
    Plan result;
    result.folder = folder;
    result.selected = std::move(selected);
    result.portable = true;
    result.start = false;
    return result;
}

bool present(const std::filesystem::path& path) { return std::filesystem::exists(path); }

}

MT_TEST(package_follows_a_program_and_checks_its_files) {
    const Place place;
    const auto package = Package::open(makePackage(place, "1.0", "a"));
    MT_CHECK(package);
    MT_EQ(package->version(), "1.0");
    MT_EQ(package->files().size(), 8u);
    package->extract("mt-core.exe", place.path / L"out" / L"core.exe", {});
    MT_EQ(get(place.path / L"out" / L"core.exe"), "core a");
    MT_CHECK(!Package::open(place.path / L"head.exe"));
}

MT_TEST(names_outside_the_folder_are_refused) {
    for (const auto* name : {"", "/a", "../a", "a/../b", "a//b", "C:/a", "a\\b", "a/.", "a.", "a/b "}) MT_CHECK(!safeName(name));
    for (const auto* name : {"a", "a/b.c", "engines/qpdf/12.4/bin/qpdf.exe", ".setup"}) MT_CHECK(safeName(name));
}

MT_TEST(damaged_package_never_installs_wrong_files) {
    const Place place;
    const auto file = makePackage(place, "1.0", "a");
    const auto original = get(file);
    const ModuleSelection everything{"screen.region", "screen.scroll", "pdf.merge", "pdf.repair"};
    const auto folder = place.path / L"program";
    int refused = 0, harmless = 0;
    for (std::size_t at = 24; at < original.size(); at += 29) {
        auto bytes = original;
        bytes[at] = static_cast<char>(bytes[at] ^ 0x15);
        put(file, bytes);
        std::filesystem::remove_all(folder);
        const auto package = Package::open(file);
        const auto report = package ? install({&*package}, plan(folder, everything), {}) : Report{};
        if (!report.ok) {
            ++refused;
            MT_CHECK(!present(folder / L"mt-core.exe"));
            continue;
        }
        ++harmless;
        MT_EQ(get(folder / L"mt-core.exe"), "core a");
        MT_EQ(get(folder / L"mt-screen.exe"), "screen a");
        MT_EQ(get(folder / L"engines" / L"qpdf" / L"1" / L"qpdf.exe"), "qpdf");
    }
    std::printf("damaged: %d refused, %d harmless of %zu bytes\n", refused, harmless, original.size());
    MT_CHECK(refused > harmless);
}

MT_TEST(only_selected_modules_reach_the_disk_and_can_be_added_later) {
    const Place place;
    const auto folder = place.path / L"program";
    const auto package = Package::open(makePackage(place, "1.0", "a"));
    auto report = install({&*package}, plan(folder, {"screen.region"}), {});
    MT_CHECK(report.ok);
    MT_CHECK(present(folder / L"mt-screen.exe"));
    MT_CHECK(!present(folder / L"mt-worker.exe"));
    MT_CHECK(!present(folder / L"engines"));
    MT_CHECK(!present(folder / L".setup"));
    const auto state = parseJson(get(folder / L"modules.json"));
    MT_EQ((*state)["absent"].asArray().size(), 3u);

    const auto cache = Package::open(folder / L"setup" / L"files.zip");
    MT_CHECK(cache);
    MT_CHECK(!cache->files().contains("engines/qpdf/1/qpdf.exe"));
    report = install({&*cache, &*package}, plan(folder, {"pdf.repair"}), {});
    MT_CHECK(report.ok);
    MT_CHECK(present(folder / L"engines" / L"qpdf" / L"1" / L"qpdf.exe"));
    MT_CHECK(!present(folder / L"engines" / L"pdfium"));
    MT_CHECK(!present(folder / L"mt-screen.exe"));
    MT_CHECK(present(folder / L"settings.json"));
}

MT_TEST(update_replaces_files_and_keeps_foreign_ones) {
    const Place place;
    const auto folder = place.path / L"program";
    const auto first = Package::open(makePackage(place, "1.0", "a"));
    MT_CHECK(install({&*first}, plan(folder, {"screen.region"}), {}).ok);
    put(folder / L"mine.txt", "mine");
    const auto second = Package::open(makePackage(place, "2.0", "b"));
    MT_CHECK(install({&*second}, plan(folder, {"screen.region"}), {}).ok);
    MT_EQ(get(folder / L"mt-core.exe"), "core b");
    MT_EQ(get(folder / L"mine.txt"), "mine");
    MT_EQ(readInstalled(folder)->version, "2.0");
    MT_CHECK(uninstall(folder, false).ok);
    MT_CHECK(!present(folder / L"mt-core.exe"));
    MT_CHECK(!present(folder / L"assets"));
    MT_EQ(get(folder / L"mine.txt"), "mine");
}

MT_TEST(busy_file_returns_the_old_version) {
    const Place place;
    const auto folder = place.path / L"program";
    const auto first = Package::open(makePackage(place, "1.0", "a"));
    MT_CHECK(install({&*first}, plan(folder, {"screen.region"}), {}).ok);
    const auto second = Package::open(makePackage(place, "2.0", "b"));
    {
        const WinHandle held(CreateFileW((folder / L"mt-screen.exe").c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr));
        const auto report = install({&*second}, plan(folder, {"screen.region"}), {});
        MT_CHECK(!report.ok);
        MT_EQ(report.errorKey, "setup.error.busy");
    }
    MT_EQ(get(folder / L"mt-core.exe"), "core a");
    MT_EQ(get(folder / L"mt-screen.exe"), "screen a");
    MT_EQ(readInstalled(folder)->version, "1.0");
}

MT_TEST(interrupted_replacement_is_rolled_back) {
    const Place place;
    const auto folder = place.path / L"program";
    put(folder / L"a.txt", "old a");
    put(folder / L"b.txt", "old b");
    struct Stop {};
    for (std::size_t stopAt = 0; stopAt < 4; ++stopAt) {
        Exchange exchange(folder);
        for (const auto* name : {"a.txt", "b.txt", "c/d.txt"}) put(exchange.staged(name), "new");
        const auto work = folder / L".setup", saved = place.path / L"saved";
        exchange.onStep = [&](std::size_t step) {
            if (step != stopAt) return;
            std::filesystem::remove_all(saved);
            std::filesystem::copy(folder, saved, std::filesystem::copy_options::recursive);
        };
        exchange.commit({"a.txt", "b.txt", "c/d.txt"}, {});
        if (stopAt < 3) {
            MT_CHECK(Exchange::unfinished(saved));
            Exchange::recover(saved);
            MT_EQ(get(saved / L"a.txt"), "old a");
            MT_EQ(get(saved / L"b.txt"), "old b");
            MT_CHECK(!present(saved / L"c" / L"d.txt"));
        }
        MT_EQ(get(folder / L"a.txt"), "new");
        put(folder / L"a.txt", "old a");
        put(folder / L"b.txt", "old b");
        std::filesystem::remove_all(folder / L"c");
    }
}

MT_TEST(foreign_folder_gets_its_own_subfolder) {
    const Place place;
    put(place.path / L"photo.jpg", "x");
    MT_EQ(programFolder(place.path), place.path / L"MultiTool");
    MT_EQ(programFolder(place.path / L"new"), place.path / L"new");
    MT_EQ(folderProblem(place.path), "setup.error.folder_foreign");
    MT_EQ(folderProblem(L"C:\\Windows\\Temp\\x"), "setup.error.folder_system");
    MT_EQ(folderProblem(L"relative"), "setup.error.folder_local");
}

MT_TEST(moving_the_home_keeps_everything_or_nothing) {
    const Place place;
    const auto from = place.path / L"старая", to = place.path / L"new" / L"home";
    put(from / L"Data" / L"settings.json", "{}");
    put(from / L"Screenshots" / L"a.png", std::string(5000, 'x'));
    std::filesystem::create_directories(from / L"Recordings");
    bool refused = false;
    try { moveTree(from, to, [] { return false; }, {}); } catch (const Failure&) { refused = true; }
    MT_CHECK(refused);
    MT_CHECK(present(from / L"Screenshots" / L"a.png"));
    moveTree(from, to, [] { return true; }, {});
    MT_EQ(get(to / L"Screenshots" / L"a.png").size(), 5000u);
    MT_CHECK(!present(from));

    const auto files = copyTree(to, place.path / L"copy", {});
    MT_EQ(files.size(), 2u);
    std::stop_source stop;
    stop.request_stop();
    bool cancelled = false;
    try { copyTree(to, place.path / L"second", stop.get_token()); } catch (const Failure& failure) { cancelled = failure.cancelled; }
    MT_CHECK(cancelled);
    MT_CHECK(!present(place.path / L"second"));
    for (const auto& wrong : {place.path / L"copy", to / L"inner"}) {
        bool failed = false;
        try { moveTree(to, wrong, [] { return true; }, {}); } catch (const Failure&) { failed = true; }
        MT_CHECK(failed);
    }
}

MT_TEST(copying_the_home_replaces_an_unfinished_copy) {
    const Place place;
    const auto from = place.path / L"old", to = place.path / L"new";
    put(from / L"Data" / L"settings.json", "{}");
    put(from / L"Data" / L"held.bin", "held");
    put(place.path / L"new.multitool-partial" / L"Data" / L"settings.json", "half");
    {
        const WinHandle held(CreateFileW((from / L"Data" / L"held.bin").c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr));
        bool refused = false;
        try { moveTree(from, to, [] { return false; }, {}); } catch (const Failure&) { refused = true; }
        MT_CHECK(refused);
        MT_CHECK(!present(to));
        MT_CHECK(present(from / L"Data" / L"settings.json"));
        moveTree(from, to, [] { return true; }, {});
    }
    MT_EQ(get(to / L"Data" / L"settings.json"), "{}");
    MT_EQ(get(to / L"Data" / L"held.bin"), "held");
    MT_CHECK(!present(from / L"Data" / L"settings.json"));
    MT_CHECK(!present(place.path / L"new.multitool-partial"));
}

MT_TEST(damaged_program_file_is_replaced) {
    const Place place;
    const auto package = Package::open(makePackage(place, "1.0", "a"));
    const auto folder = place.path / L"MultiTool";
    MT_CHECK(install({&*package}, plan(folder, {"screen.region"}), {}).ok);
    const auto good = get(folder / L"mt-core.exe");
    put(folder / L"mt-core.exe", std::string(good.size(), '\0'));
    MT_CHECK(install({&*package}, plan(folder, {"screen.region"}), {}).ok);
    MT_EQ(get(folder / L"mt-core.exe"), good);
}

MT_TEST(foreign_files_are_never_taken_as_the_home) {
    const Place place;
    const auto photos = place.path / L"Photos", ours = place.path / L"Ours", half = place.path / L"Half";
    put(photos / L"a.jpg", "x");
    put(ours / L"Data" / L"settings.json", "{}");
    put(half / L"Data.multitool-partial" / L"settings.json", "{}");
    MT_EQ(homeProblem(photos, L"D:\\p"), "setup.error.home_busy");
    MT_CHECK(homeProblem(ours, L"D:\\p").empty());
    MT_CHECK(homeProblem(half, L"D:\\p").empty());
    MT_EQ(homeProblem(place.path / L"Programs", place.path / L"Programs" / L"MultiTool"), "setup.error.home_program");
}

MT_TEST(old_places_are_joined_into_one_folder) {
    const Place place;
    const auto roaming = place.path / L"roaming", local = place.path / L"local", data = place.path / L"home" / L"Data";
    const auto fill = [&] {
        put(roaming / L"settings.json", "{}");
        put(roaming / L"jobs" / L"a.json", "1");
        put(local / L"jobs" / L"a.json", "2");
        put(local / L"clipboard" / L"index.bin", "index");
        put(local / L"studio-webview" / L"cache", "cache");
    };
    fill();
    bool failed = false;
    try { takeLegacy(roaming, local, data, [] { return false; }, {}); } catch (const Failure&) { failed = true; }
    MT_CHECK(failed);
    MT_CHECK(present(roaming / L"settings.json"));
    MT_CHECK(present(local / L"clipboard" / L"index.bin"));
    MT_CHECK(!present(data / L"settings.json"));
    takeLegacy(roaming, local, data, [] { return true; }, {});
    MT_EQ(get(data / L"settings.json"), "{}");
    MT_EQ(get(data / L"clipboard" / L"index.bin"), "index");
    MT_CHECK(!present(data / L"jobs"));
    MT_CHECK(!present(roaming));
    MT_CHECK(!present(local));
}

MT_TEST(home_place_is_checked) {
    MT_CHECK(homeProblem(L"D:\\MultiTool files", L"D:\\Programs\\MultiTool").empty());
    MT_EQ(homeProblem(L"C:\\", L"D:\\p"), "setup.error.home_local");
    MT_EQ(homeProblem(L"\\\\server\\share\\x", L"D:\\p"), "setup.error.home_local");
    MT_EQ(homeProblem(L"D:\\p\\", L"D:\\P"), "setup.error.home_program");
    MT_EQ(homeProblem(L"C:\\Windows\\MultiTool", L"D:\\p"), "setup.error.home_system");
}

MT_TEST(selection_accepts_groups_and_items) {
    const auto catalog = *readModules(*parseJson(modules));
    MT_EQ(parseSelection(catalog, "screen,pdf.merge")->size(), 3u);
    MT_CHECK(!parseSelection(catalog, "screen,unknown"));
    MT_CHECK(fileNeeded(catalog, {"pdf.merge"}, "engines/pdfium/1/pdfium.dll"));
    MT_CHECK(!fileNeeded(catalog, {"pdf.merge"}, "engines/qpdf/1/qpdf.exe"));
    MT_CHECK(!fileNeeded(catalog, {"pdf.merge"}, "engines/pdfium-other/1"));
}

MT_TEST(paths_are_compared_by_parts) {
    MT_CHECK(inside(L"D:\\Programs", L"d:\\programs\\MultiTool"));
    MT_CHECK(!inside(L"D:\\Prog", L"D:\\Programs\\MultiTool"));
    MT_CHECK(samePath(L"D:\\A\\", L"d:/a"));
}

MT_TEST(engine_is_downloaded_checked_and_unpacked) {
    const Place place;
    const auto zip = place.path / L"pack.zip";
    {
        const auto output = formats::OutputFile::create(zip);
        formats::ZipWriter writer(**output);
        const std::string program(200000, 'e');
        MT_CHECK(writer.add("tool-1.0/bin/tool.exe", formats::asBytes(program)));
        MT_CHECK(writer.finish());
        MT_CHECK((*output)->commit());
    }
    const auto body = get(zip);
    const Server server(body);
    EngineInfo info;
    info.id = "tool";
    info.name = "Tool";
    info.archive = "zip";
    info.file = "tool-1.0/bin/tool.exe";
    info.url = server.address("pack.zip");
    info.sha256 = fileDigest(zip);
    info.sizeBytes = body.size();
    std::uint64_t received = 0;
    const auto folder = place.path / L"engines" / L"tool" / L"1.0";
    fetchEngine(info, folder, place.path / L"work", {}, {}, [&](std::uint64_t count) { received += count; });
    MT_EQ(received, body.size());
    MT_EQ(std::filesystem::file_size(folder / L"tool-1.0" / L"bin" / L"tool.exe"), 200000u);

    const auto target = place.path / L"again.zip";
    MT_EQ(failureOf([&] { fetch({info.url, std::string(64, '0'), body.size()}, target, {}); }), "setup.error.checksum");
    MT_EQ(failureOf([&] { fetch({info.url, info.sha256, body.size() - 1}, target, {}); }), "setup.error.checksum");
    MT_EQ(failureOf([&] { fetch({server.address("missing"), info.sha256, body.size()}, target, {}); }), "setup.error.network");
    MT_EQ(failureOf([&] { fetch({"http://example.invalid/pack.zip", info.sha256, body.size()}, target, {}); }), "setup.error.network");
    std::stop_source stop;
    stop.request_stop();
    MT_EQ(failureOf([&] { fetch({info.url, info.sha256, body.size()}, target, stop.get_token()); }), "cancelled");
    MT_CHECK(!present(target));
}
