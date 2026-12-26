#include "info.h"
#include "network.h"
#include "process_list.h"
#include "shutdown.h"
#include "test.h"
#include "volume.h"

#include "shared/process_launch.h"

#include <winsock2.h>

#include <algorithm>

using namespace mt;
using namespace mt::system;

namespace mt::system { web::Module module(); }

namespace {

Json run(std::string_view operation, const Json& input = Json::Object{}) {
    web::Call call;
    call.progress = [](Json) {};
    return module().operations.find(operation)->second(input, call);
}

std::string refusal(std::string_view operation, const Json& input) {
    try { run(operation, input); } catch (const web::ToolError& error) { return error.key; }
    return {};
}

const Json* row(const Json& list, std::uint32_t pid) {
    const auto& items = list["items"].asArray();
    const auto found = std::ranges::find_if(items, [&](const Json& item) { return item["pid"].asInt() == pid; });
    return found == items.end() ? nullptr : &*found;
}

}

MT_TEST(process_list_has_this_process) {
    const auto list = run("system.processes.list");
    const auto* own = row(list, GetCurrentProcessId());
    MT_CHECK(own && (*own)["name"].asString() == "mt_test_tools_system.exe" && (*own)["path"].asString().ends_with("mt_test_tools_system.exe"));
    MT_EQ((*own)["started"].asString(), std::to_string(startOf(GetCurrentProcess())));
    MT_CHECK((*own)["memory"].asInt() > 100000 && (*own)["cpu"].asInt() >= 0 && list["cores"].asInt() > 0);
    MT_CHECK(row(list, 4) && list["items"].asArray().size() > 20);
}

MT_TEST(system_and_own_processes_are_not_closed) {
    MT_EQ(closeRefusal({4, false, false, false, L"System"}), "tools.process.system");
    MT_EQ(closeRefusal({500, false, true, false, L"a.exe"}), "tools.process.system");
    MT_EQ(closeRefusal({500, false, false, true, L"a.exe"}), "tools.process.system");
    MT_EQ(closeRefusal({500, false, false, false, L"CSRSS.exe"}), "tools.process.system");
    MT_EQ(closeRefusal({500, true, false, false, L"mt-tools.exe"}), "tools.process.own");
    MT_EQ(closeRefusal({500, false, false, false, L"notepad.exe"}), "");
    MT_EQ(refusal("system.processes.close", Json::Object{{"pid", 4}, {"started", "0"}, {"force", false}}), "tools.process.system");
    MT_EQ(refusal("system.processes.close", Json::Object{{"pid", GetCurrentProcessId()}, {"started", "0"}, {"force", false}}), "tools.process.own");
}

MT_TEST(explorer_with_the_desktop_is_not_closed) {
    MT_EQ(closeRefusal({500, false, false, false, L"explorer.exe", true}), "tools.process.shell");
    MT_EQ(closeRefusal({500, false, false, false, L"explorer.exe", false}), "");
    DWORD shell = 0;
    GetWindowThreadProcessId(GetShellWindow(), &shell);
    if (shell) for (const bool force : {false, true}) MT_EQ(refusal("system.processes.close", Json::Object{{"pid", shell}, {"started", "0"}, {"force", force}}), "tools.process.shell");
}

MT_TEST(own_programs_are_recognised_by_folder_and_name) {
    const std::filesystem::path folder(L"C:\\Tools\\MultiTool");
    for (const auto* name : {L"mt.exe", L"MT-CORE.EXE", L"Mt-Tools.exe", L"mt-clip.exe"}) MT_CHECK(ownProgram(folder / name, folder) && ownProgram(std::filesystem::path(L"c:\\tools\\multitool") / name, folder));
    MT_CHECK(!ownProgram(folder / L"mtool.exe", folder) && !ownProgram(folder / L"sub" / L"mt.exe", folder) && !ownProgram(L"C:\\Other\\mt.exe", folder) && !ownProgram(L"", folder));
}

MT_TEST(process_is_closed_only_by_its_start_time) {
    wchar_t folder[MAX_PATH]{};
    GetSystemDirectoryW(folder, MAX_PATH);
    const auto child = launchProcess(std::filesystem::path(folder) / L"PING.EXE", {L"-n", L"60", L"127.0.0.1"}, nullptr, {}, CREATE_NO_WINDOW);
    MT_CHECK(child);
    const auto id = GetProcessId(child.get());
    const auto started = std::to_string(startOf(child.get()));
    const auto input = [&](std::string time, bool force) { return Json::Object{{"pid", id}, {"started", std::move(time)}, {"force", force}}; };
    const auto wrong = refusal("system.processes.close", input("1", true));
    const auto polite = run("system.processes.close", input(started, false));
    const bool alive = WaitForSingleObject(child.get(), 0) == WAIT_TIMEOUT;
    const auto forced = run("system.processes.close", input(started, true));
    if (WaitForSingleObject(child.get(), 0) == WAIT_TIMEOUT) TerminateProcess(child.get(), 1);
    MT_EQ(wrong, "tools.process.gone");
    MT_CHECK(alive && !polite["closed"].asBool() && polite["windows"].asInt() == 0);
    MT_CHECK(forced["closed"].asBool());
}

MT_TEST(ports_show_the_listening_process) {
    WSADATA data{};
    MT_CHECK(WSAStartup(MAKEWORD(2, 2), &data) == 0);
    const auto listener = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    int size = sizeof(address);
    const bool ready = bind(listener, reinterpret_cast<sockaddr*>(&address), size) == 0 && listen(listener, 1) == 0 && getsockname(listener, reinterpret_cast<sockaddr*>(&address), &size) == 0;
    const auto list = run("system.ports.list");
    closesocket(listener);
    WSACleanup();
    MT_CHECK(ready);
    const auto& items = list["items"].asArray();
    const auto mine = std::ranges::find_if(items, [&](const Json& item) { return item["pid"].asInt() == GetCurrentProcessId() && item["port"].asInt() == ntohs(address.sin_port); });
    MT_CHECK(mine != items.end() && (*mine)["protocol"].asString() == "TCP" && (*mine)["local"].asString() == "127.0.0.1" && (*mine)["state"].asString() == "listen");
}

MT_TEST(sessions_of_one_program_are_one_line) {
    const auto groups = groupedSessions({{"b", "B", 0.2f, true, false, false}, {"a", "A", 1, false, false, false}, {"b", "B", 0.7f, false, true, false}, {"system", "", 1, false, false, true}});
    MT_CHECK(groups.size() == 3 && groups[0].system && groups[1].key == "a");
    MT_CHECK(groups[2].volume == 0.7f && !groups[2].muted && groups[2].active);
}

MT_TEST(windows_and_battery_facts_are_corrected) {
    MT_EQ(windowsName("Windows 10 Pro", 22631), "Windows 11 Pro");
    MT_EQ(windowsName("Windows 10 Pro", 19045), "Windows 10 Pro");
    MT_EQ(batteryHealth(40000, 50000).value(), 80);
    MT_EQ(batteryHealth(52000, 50000).value(), 100);
    MT_CHECK(!batteryHealth(40000, 0) && !batteryHealth(0xFFFFFFFF, 50000));
}

MT_TEST(equal_video_adapters_are_one_line) {
    const auto list = distinct({{"Card", 8}, {"Built in", 1}, {"Card", 8}, {"Card", 8}, {"Card", 4}});
    MT_CHECK(list.size() == 3 && list[0].name == "Card" && list[1].name == "Built in" && list[2].memory == 4);
}

MT_TEST(device_names_in_any_bytes_are_readable) {
    MT_EQ(deviceText("  SSD \xFF\x01X  "), "SSD   X");
    MT_EQ(deviceText("\x01 "), "");
}

MT_TEST(network_names_are_checked) {
    MT_CHECK(*reverseName(L"8.8.4.1") == L"1.4.8.8.in-addr.arpa");
    MT_CHECK(*reverseName(L"2001:db8::1") == L"1.0.0.0.0.0.0.0.0.0.0.0.0.0.0.0.0.0.0.0.0.0.0.0.8.b.d.0.1.0.0.2.ip6.arpa");
    MT_CHECK(!reverseName(L"site.test"));
    MT_CHECK(hostText(L"site.test") && hostText(L"::1") && hostText(L"\u0441\u0430\u0439\u0442.\u0440\u0444"));
    for (const auto* bad : {L"", L"-n", L"a b", L"http://a", L"a/b", L"a;b"}) MT_CHECK(!hostText(bad));
    MT_CHECK(addressText("1.2.3.4") && addressText("::1") && !addressText("<html>"));
}

MT_TEST(ping_reaches_this_computer) {
    const auto answer = run("system.network.ping", Json::Object{{"host", "127.0.0.1"}});
    MT_CHECK(answer["address"].asString() == "127.0.0.1" && answer["times"].asArray().size() == 4 && answer["times"].asArray().front().isInt());
}

MT_TEST(late_deadline_after_sleep_is_not_performed) {
    MT_CHECK(dueState(1000, 999) == Due::Wait && dueState(1000, 1000) == Due::Now && dueState(1000, 31000) == Due::Now && dueState(1000, 31001) == Due::Missed);
}

MT_TEST(dangerous_requests_are_checked_before_anything_happens) {
    for (const auto& input : {Json(Json::Object{{"kind", "sleep"}, {"seconds", 600}, {"force", false}}), Json(Json::Object{{"kind", "shutdown"}, {"seconds", 0}, {"force", false}}),
        Json(Json::Object{{"kind", "shutdown"}, {"seconds", 600}}), Json(Json::Object{{"kind", "shutdown"}, {"seconds", 700000}, {"force", false}})}) MT_EQ(refusal("system.shutdown.schedule", input), "tools.error.input");
    for (const auto& input : {Json(Json::Object{{"kind", "shutdown"}, {"at", 1}}), Json(Json::Object{{"kind", "lock"}, {"at", 1}}), Json(Json::Object{{"kind", "lock"}})}) MT_EQ(refusal("system.shutdown.hold", input), "tools.error.input");
    MT_EQ(refusal("system.volume.set", Json::Object{{"key", "master"}}), "tools.error.input");
    MT_EQ(refusal("system.volume.set", Json::Object{{"key", "master"}, {"volume", 101}}), "tools.error.input");
    MT_EQ(refusal("system.audio.choose", Json::Object{{"id", "x"}}), "tools.error.input");
}

MT_TEST(reading_operations_work_on_this_computer) {
    MT_CHECK(run("system.shutdown.state")["started"].asInt() > 0);
    MT_CHECK(run("system.startup.list")["items"].isArray());
    MT_CHECK(!run("system.hosts.read")["digest"].asString().empty());
    const auto variables = run("system.environment.read");
    const auto info = run("system.info.read");
    MT_CHECK(info["windows"]["name"].asString().starts_with("Windows") && !info["processor"]["name"].asString().empty() && info["processor"]["cores"].asInt() > 0);
    MT_CHECK(info["memory"]["total"].asInt() > 0 && !info["volumes"].asArray().empty());
    MT_CHECK(run("system.network.adapters")["items"].isArray());
    MT_CHECK(!variables["machine"].asArray().empty() && variables["last"].isNull());
}
