#include "elevated.h"
#include "environment.h"
#include "hosts.h"
#include "startup.h"
#include "wifi.h"
#include "test.h"

#include "shared/elevated.h"
#include "shared/paths.h"
#include "shared/process_launch.h"

#include <fstream>
#include <map>
#include <thread>

using namespace mt;
using namespace mt::system;

namespace {

template<class Work>
std::string refused(Work work) {
    try { work(); } catch (const web::ToolError& error) { return error.key; }
    return {};
}

std::filesystem::path place(std::wstring_view name) {
    const auto folder = dataDir() / L"system-tests";
    std::filesystem::create_directories(folder);
    return folder / name;
}

void put(const std::filesystem::path& file, std::string_view text) { std::ofstream(file, std::ios::binary) << text; }

WinHandle self() { return WinHandle(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE, GetCurrentProcessId())); }

Json variable(std::string_view name, Json before, Json value, std::string_view kind = "text") {
    return Json::Object{{"name", name}, {"before", std::move(before)}, {"value", std::move(value)}, {"kind", kind}};
}

}

MT_TEST(hosts_lines_are_checked) {
    MT_CHECK(!wrongHostsLine(""));
    MT_CHECK(!wrongHostsLine("# заметка\r\n\r\n127.0.0.1 localhost my-site.test # мой\r\n\t::1\tlocalhost\r\nfe80::1 a_b\n"));
    MT_EQ(wrongHostsLine("127.0.0.1 a\n127.0.0.1\n").value(), 2u);
    for (const std::string_view line : {"127.0.0 a", "300.1.1.1 a", "a 127.0.0.1", "127.0.0.1 сайт", "127.0.0.1 a..b", "127.0.0.1 a;b", "127.0.0.1 a\x01", "::1%4 a", "127.0.0.1 http://a"})
        MT_CHECK(wrongHostsLine(line));
    MT_CHECK(wrongHostsLine(std::string("127.0.0.1 a # x\0y", 17)));
    MT_CHECK(wrongHostsLine("127.0.0.1 " + std::string(64, 'a')) && !wrongHostsLine("127.0.0.1 " + std::string(63, 'a')));
}

MT_TEST(hosts_is_replaced_only_when_nobody_changed_it) {
    const auto file = place(L"hosts");
    put(file, "127.0.0.1 a\r\n");
    replaceHosts(file, "127.0.0.1 b\r\n", digestOf("127.0.0.1 a\r\n"));
    MT_EQ(readFile(file).value(), "127.0.0.1 b\r\n");
    MT_EQ(refused([&] { replaceHosts(file, "x", digestOf("127.0.0.1 a\r\n")); }), "hosts.changed");
    SetFileAttributesW(file.c_str(), FILE_ATTRIBUTE_READONLY);
    MT_EQ(refused([&] { replaceHosts(file, "x", digestOf("127.0.0.1 b\r\n")); }), "hosts.read_only");
    SetFileAttributesW(file.c_str(), FILE_ATTRIBUTE_NORMAL);
    MT_EQ(readFile(file).value(), "127.0.0.1 b\r\n");
    std::filesystem::remove(file);
    replaceHosts(file, "new", digestOf(""));
    MT_EQ(readFile(file).value(), "new");
}

MT_TEST(hosts_survives_a_failed_replacement) {
    const auto file = place(L"hosts-failing");
    const auto leftovers = [&] {
        int count = 0;
        for (const auto& entry : std::filesystem::directory_iterator(file.parent_path())) count += entry.path().filename().native().starts_with(L"hosts-failing.");
        return count;
    };
    const auto attempt = [&](const ReplaceStep& step) {
        put(file, "old");
        return refused([&] { replaceHosts(file, "new", digestOf("old"), step); });
    };
    using Path = const std::filesystem::path&;
    MT_EQ(attempt([](Path, Path, Path) -> DWORD { return ERROR_UNABLE_TO_MOVE_REPLACEMENT; }), "hosts.write");
    MT_CHECK(readFile(file).value() == "old" && leftovers() == 0);
    MT_EQ(attempt([](Path from, Path, Path backup) -> DWORD { std::filesystem::rename(from, backup); return ERROR_UNABLE_TO_MOVE_REPLACEMENT_2; }), "hosts.write");
    MT_CHECK(readFile(file).value() == "old" && leftovers() == 0);
    MT_EQ(attempt([](Path from, Path, Path) -> DWORD { std::filesystem::remove(from); return ERROR_UNABLE_TO_MOVE_REPLACEMENT; }), "");
    MT_CHECK(readFile(file).value() == "new" && leftovers() == 0);
    MT_EQ(attempt({}), "");
    MT_CHECK(readFile(file).value() == "new" && leftovers() == 0);
}

MT_TEST(odd_hosts_lines_that_were_there_stay) {
    const std::string_view old = "odd line\r\n127.0.0.1 a\r\n";
    MT_CHECK(!wrongHostsLine("127.0.0.1 b\nodd line\n", old));
    MT_EQ(wrongHostsLine("odd line\r\nodd line 2\r\n", old).value(), 2u);
    MT_EQ(wrongHostsLine("odd line", "").value(), 1u);
}

MT_TEST(lost_answer_is_checked_by_the_result) {
    const auto fail = [](const char* key) { return [key] { throw web::ToolError(key); }; };
    MT_EQ(refused([&] { settle(fail("tools.elevated.failed"), [] { return true; }); }), "");
    MT_EQ(refused([&] { settle(fail("tools.elevated.failed"), [] { return false; }); }), "tools.elevated.failed");
    MT_EQ(refused([&] { settle(fail("tools.elevated.declined"), []() -> bool { throw std::runtime_error("read"); }); }), "tools.elevated.declined");
}

MT_TEST(hosts_copies_are_kept_and_limited) {
    const auto folder = place(L"copies");
    std::filesystem::remove_all(folder);
    SYSTEMTIME time{2026, 1, 0, 1, 10, 0, 0, 0};
    for (WORD i = 0; i < 25; ++i) {
        time.wMinute = i;
        keepHostsCopy(folder, "text " + std::to_string(i), time);
    }
    time.wMinute = 30;
    keepHostsCopy(folder, "text 24", time);
    const auto files = hostsCopies(folder);
    MT_EQ(files.size(), 20u);
    MT_CHECK(files.front().filename() == L"hosts-2026-01-01-102400.txt");
    MT_EQ(readFile(files.back()).value(), "text 5");
}

MT_TEST(hosts_in_the_old_encoding_becomes_unicode) {
    MT_EQ(hostsText("\xEF\xBB\xBF" "127.0.0.1 a"), "127.0.0.1 a");
    MT_EQ(hostsText("# \xD0\xB0"), "# а");
    const auto old = hostsText("# \xE0\n1.1.1.1 a");
    MT_CHECK(old.ends_with("\n1.1.1.1 a") && old.starts_with("# "));
}

MT_TEST(variable_changes_are_checked) {
    MT_CHECK(checkedChange(variable("NAME", nullptr, "x"), false).kind == REG_SZ);
    MT_CHECK(checkedChange(variable("Path", "a", "%X%", "expand"), true).kind == REG_EXPAND_SZ);
    for (const std::string_view name : {"A=B", " A", "A ", "A\nB"}) MT_EQ(refused([&] { checkedChange(variable(name, nullptr, "x"), false); }), "environment.name");
    MT_CHECK(!refused([] { checkedChange(variable("", nullptr, "x"), false); }).empty());
    MT_EQ(refused([] { checkedChange(variable("A", nullptr, std::string(32768, 'x')), false); }), "environment.long");
    MT_EQ(refused([] { checkedChange(variable("pATH", "a", nullptr), true); }), "environment.kept");
    MT_EQ(refused([] { checkedChange(variable("Path", "a", ""), true); }), "environment.kept");
    MT_EQ(refused([] { checkedChange(variable("Path", "a", nullptr), false); }), "");
    MT_EQ(refused([] { checkedChange(variable("A", 5, "x"), false); }), "tools.error.input");
    MT_EQ(refused([] { checkedChange(variable("A", nullptr, "x", "binary"), false); }), "tools.error.input");
}

MT_TEST(variable_journal_is_sealed_and_limited) {
    const auto file = place(L"environment.bin");
    std::filesystem::remove(file);
    MT_CHECK(readJournal(file).asArray().empty() && !forgetLast(file));
    for (int i = 0; i < 53; ++i) remember(file, Json::Object{{"name", "SECRET_NAME"}, {"before", i}});
    MT_EQ(readJournal(file).asArray().size(), 50u);
    MT_EQ(readJournal(file).asArray().back()["before"].asInt(), 52);
    MT_CHECK(readFile(file)->find("SECRET_NAME") == std::string::npos);
    MT_CHECK(forgetLast(file));
    MT_EQ(readJournal(file).asArray().back()["before"].asInt(), 51);
    put(file, "damaged");
    MT_CHECK(readJournal(file).asArray().empty());
}

MT_TEST(path_folders_are_looked_up_without_the_network) {
    MT_EQ(folderState(place(L"x").parent_path().native()), "found");
    MT_EQ(folderState(L"\"" + place(L"x").parent_path().native() + L"\""), "found");
    MT_EQ(folderState(place(L"no such folder").native()), "missing");
    MT_EQ(folderState(L"%SystemRoot%"), "found");
    MT_EQ(folderState(L"\\\\server\\share"), "unknown");
    MT_EQ(folderState(L"%MT_NO_SUCH_VARIABLE%\\bin"), "unknown");
}

MT_TEST(startup_approval_matches_windows) {
    MT_CHECK(startupEnabled({}));
    for (const auto first : std::to_array<std::uint8_t>({2, 6, 0})) MT_CHECK(startupEnabled(std::array{first}));
    for (const auto first : std::to_array<std::uint8_t>({3, 7, 1})) MT_CHECK(!startupEnabled(std::array{first}));
    const FILETIME time{0x04030201, 0x08070605};
    const auto off = startupApproval(false, time);
    MT_CHECK(!startupEnabled(off) && off[4] == 1 && off[11] == 8);
    const auto on = startupApproval(true, time);
    MT_CHECK(startupEnabled(on) && on[0] == 2 && on[4] == 0);
}

MT_TEST(startup_command_gives_its_program) {
    const auto exists = [](const std::wstring& path) { return path == L"C:\\Program Files\\A B\\a.exe" || path == L"C:\\tool.exe"; };
    MT_CHECK(programOf(L"\"C:\\Program Files\\A B\\a.exe\" --x", exists) == L"C:\\Program Files\\A B\\a.exe");
    MT_CHECK(programOf(L"C:\\Program Files\\A B\\a.exe -m \"q w\"", exists) == L"C:\\Program Files\\A B\\a.exe");
    MT_CHECK(programOf(L"C:\\tool /s", exists) == L"C:\\tool.exe");
    MT_CHECK(programOf(L"C:\\Gone Away\\b.exe /s", exists) == L"C:\\Gone Away\\b.exe");
    MT_CHECK(programOf(L"\"C:\\Gone\\b.exe", exists) == L"C:\\Gone\\b.exe");
    MT_CHECK(programOf(L"   ", exists).empty());
}

MT_TEST(wifi_profile_is_read) {
    const std::wstring start = L"<?xml version=\"1.0\"?><WLANProfile><name>Profile 2</name><SSIDConfig><SSID><hex>41</hex><name>Caf&#233; &amp; &lt;b&gt;</name></SSID><nonBroadcast>true</nonBroadcast></SSIDConfig>"
        L"<MSM><security><authEncryption><authentication>WPA2PSK</authentication><encryption>AES</encryption></authEncryption>";
    const auto open = readWifiProfile(start + L"<sharedKey><keyType>passPhrase</keyType><protected>false</protected><keyMaterial>a&amp;b&quot;</keyMaterial></sharedKey></security></MSM></WLANProfile>");
    MT_CHECK(open.ssid == L"Caf\u00E9 & <b>" && open.hidden && open.authentication == L"WPA2PSK" && open.key == L"a&b\"" && open.hasKey && !open.sealed);
    const auto sealed = readWifiProfile(start + L"<sharedKey><protected>true</protected><keyMaterial>0100</keyMaterial></sharedKey></security></MSM></WLANProfile>");
    MT_CHECK(sealed.sealed && sealed.hasKey && sealed.key.empty());
    const auto none = readWifiProfile(start + L"</security></MSM></WLANProfile>");
    MT_CHECK(!none.hasKey && !none.sealed);
    MT_CHECK(readWifiProfile(L"<broken").ssid.empty());
}

MT_TEST(elevated_side_accepts_only_known_exact_requests) {
    const auto run = [](std::string_view operation, Json input) {
        return refused([&] { applyElevated(Json::Object{{"operation", operation}, {"input", std::move(input)}}); });
    };
    MT_EQ(run("system.hosts.read", Json::Object{}), "tools.error.unknown");
    MT_EQ(run("", Json::Object{}), "tools.error.unknown");
    MT_EQ(run("system.hosts.write", Json::Object{{"text", "x"}, {"digest", "x"}, {"path", "C:\\x"}}), "tools.error.input");
    MT_EQ(run("system.hosts.write", Json::Object{{"text", "evil line"}, {"digest", "x"}}), "hosts.line");
    MT_EQ(run("system.hosts.write", Json::Object{{"text", 5}, {"digest", "x"}}), "tools.error.input");
    MT_EQ(run("system.environment.write", variable("Path", "a", nullptr)), "environment.kept");
    MT_EQ(run("system.environment.write", Json::Object{{"name", "A"}}), "tools.error.input");
    MT_EQ(run("system.startup.switch", Json::Object{{"source", "elsewhere"}, {"name", "a"}, {"enabled", true}}), "tools.error.input");
    MT_EQ(run("system.startup.switch", Json::Object{{"source", "machine"}, {"name", "mt-no-such-entry"}, {"enabled", true}}), "startup.gone");
    MT_EQ(run("system.wifi.key", Json::Object{{"device", "x"}, {"profile", "a"}}), "tools.error.input");
    MT_EQ(refused([] { applyElevated(Json::Object{{"operation", "system.hosts.write"}}); }), "tools.error.input");
}

MT_TEST(elevated_request_and_answer_stay_in_memory) {
    const auto jobs = dataDir() / L"jobs";
    std::filesystem::remove_all(jobs);
    std::string error;
    std::thread worker;
    Json seen;
    bool served = false;
    const std::string large(3000000, 'y');
    const auto reply = elevatedExchange(Json::Object{{"operation", "x"}, {"value", large}}, [&](const std::wstring& channel, std::string&) {
        worker = std::thread([&, channel] {
            served = serveElevated(channel, [&](const Json& request) -> Json {
                seen = request;
                return Json::Object{{"ok", true}, {"data", std::string(20000, 'z')}};
            });
        });
        return self();
    }, error);
    worker.join();
    MT_CHECK(served && error.empty() && seen["value"].asString() == large && reply["data"].asString().size() == 20000);
    MT_CHECK(!std::filesystem::exists(jobs));
}

MT_TEST(elevated_exchange_reports_a_refusal) {
    std::string error;
    elevatedExchange(Json::Object{}, [&](const std::wstring& channel, std::string& key) {
        MT_CHECK(elevatedChannel(channel));
        key = "tools.elevated.declined";
        return WinHandle();
    }, error);
    MT_EQ(error, "tools.elevated.declined");
}

MT_TEST(stranger_on_the_pipe_gets_no_request) {
    wchar_t folder[MAX_PATH]{};
    GetSystemDirectoryW(folder, MAX_PATH);
    std::string error;
    std::thread worker;
    bool worked = false;
    const auto reply = elevatedExchange(Json::Object{{"secret", 1}}, [&](const std::wstring& channel, std::string&) {
        worker = std::thread([&, channel] { serveElevated(channel, [&](const Json&) -> Json { worked = true; return Json::Object{{"ok", true}}; }); });
        return launchProcess(std::filesystem::path(folder) / L"PING.EXE", {L"-n", L"3", L"127.0.0.1"}, nullptr, {}, CREATE_NO_WINDOW);
    }, error);
    worker.join();
    MT_CHECK(!worked && reply.isNull() && error == "tools.elevated.failed");
}

MT_TEST(elevated_side_needs_a_channel_of_its_own_program) {
    const auto never = [](const Json&) -> Json { throw std::runtime_error("called"); };
    for (const std::wstring_view wrong : {L"", L"x", L"C:\\a.json", L"\\\\server\\pipe\\x", L"{00000000-0000-0000-0000-000000000001}\\..\\x", L"{00000000-0000-0000-0000-000000000001}"})
        MT_CHECK(!serveElevated(wrong, never));
}
