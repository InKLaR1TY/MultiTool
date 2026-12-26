#include "area.h"
#include "freeing.h"
#include "holders.h"
#include "programs.h"
#include "refusals.h"

#include <algorithm>
#include <thread>

namespace {

using Names = std::vector<std::wstring>;

struct Holding {
    WinHandle process;
    DWORD id = 0;

    Holding(const wchar_t* mode, const std::wstring& path) {
        const auto name = L"Local\\mt-holder-" + wide(randomName());
        const WinHandle ready(CreateEventW(nullptr, TRUE, FALSE, name.c_str()));
        const auto program = (executableDir() / L"file_holder.exe").native();
        auto command = L"\"" + program + L"\" " + mode + L" \"" + path + L"\" " + name;
        STARTUPINFOW startup{sizeof(startup)};
        PROCESS_INFORMATION info{};
        MT_CHECK(CreateProcessW(program.c_str(), command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &startup, &info));
        process.reset(info.hProcess), CloseHandle(info.hThread);
        id = info.dwProcessId;
        MT_EQ(WaitForSingleObject(ready.get(), 10000), static_cast<DWORD>(WAIT_OBJECT_0));
    }
    ~Holding() { TerminateProcess(process.get(), 0), WaitForSingleObject(process.get(), 5000); }

    bool running() const { return WaitForSingleObject(process.get(), 0) == WAIT_TIMEOUT; }
    Json::Object target() const { return {{"id", static_cast<std::int64_t>(id)}, {"started", std::to_string(processes::startOf(process.get()))}}; }
};

struct Quick {
    FreeingLimits before = freeingLimits();
    std::function<bool(const std::wstring&)> usual = recycleBinFor();
    Quick() { freeingLimits() = {600, 3000, 600, 120000}, recycleBinFor() = [](const std::wstring&) { return true; }; }
    ~Quick() { freeingLimits() = before, recycleBinFor() = usual; }
};

Json paths(const Area& area, std::initializer_list<std::wstring_view> names) {
    Json::Array list;
    for (const auto name : names) list.emplace_back(area.text(name));
    return Json::Object{{"paths", std::move(list)}};
}

Json consent(const Json& plan) {
    Json::Array list;
    for (const auto& item : plan["programs"].asArray()) if (!item["closable"].asBool()) list.push_back(Json::Object{{"id", item["id"]}, {"started", item["started"]}});
    return list;
}

Json freeing(const Json& plan, bool force = false, bool many = false) { return run("file.lockers.free", Json::Object{{"plan", plan["id"]}, {"end", force ? consent(plan) : Json(Json::Array{})}, {"many", many}}); }
bool holds(const Json& found, const Holding& holding) { return std::ranges::any_of(found["items"].asArray(), [&](const Json& item) { return item["id"].asInt() == holding.id; }); }
Json one(const Holding& holding) { return Json::Object{{"items", Json::Array{holding.target()}}}; }

}

MT_TEST(protection_rules) {
    using processes::Facts;
    using processes::protection;
    const std::wstring windows = L"C:\\Windows";
    const auto rule = [&](const wchar_t* path) { return protection(Facts{900, path}, windows); };
    for (const auto name : {L"csrss", L"wininit", L"winlogon", L"services", L"lsass", L"smss", L"dwm", L"fontdrvhost", L"sihost", L"ctfmon", L"taskhostw", L"svchost", L"RuntimeBroker"})
        MT_EQ(rule((L"C:\\WINDOWS\\System32\\" + std::wstring(name) + L".exe").c_str()), "system");
    MT_EQ(rule(L"C:\\Windows\\SystemApps\\Shell\\StartMenuExperienceHost.exe"), "system");
    MT_EQ(rule(L"C:\\Windows\\explorer.exe"), "explorer");
    MT_EQ(rule(L"C:\\Windows\\System32\\notepad.exe"), "");
    MT_EQ(rule(L"C:\\Windows\\System32\\DLLHOST.exe"), "");
    MT_EQ(rule(L"C:\\Windows2\\a.exe"), "");
    MT_EQ(rule(L"D:\\Apps\\explorer.exe"), "");
    MT_EQ(rule(L""), "unseen");
    MT_EQ(protection(Facts{4, L"D:\\a.exe"}, windows), "critical");
    MT_EQ(protection(Facts{0}, windows), "critical");
    Facts facts{900, L"D:\\a.exe"};
    facts.elevated = true;
    MT_EQ(protection(facts, windows), "elevated");
    facts.stranger = true;
    MT_EQ(protection(facts, windows), "stranger");
    facts.service = true;
    MT_EQ(protection(facts, windows), "service");
    facts.guarded = true;
    MT_EQ(protection(facts, windows), "guarded");
    facts.critical = true;
    MT_EQ(protection(facts, windows), "critical");
    facts.own = true;
    MT_EQ(protection(facts, windows), "own");
}

MT_TEST(own_programs_are_known_by_real_paths) {
    const Area area;
    const auto place = [&](std::wstring_view name) { return std::filesystem::path(area.path(name)); };
    for (const auto name : {L"real\\mt-core.exe", L"real\\mt.exe", L"real\\notes.exe", L"real\\engines\\tool.exe", L"real\\data\\engines\\big.exe"}) area.write(name);
    makeJunction(area.path(L"link"), area.path(L"real"));
    for (const auto from : {L"real", L"link"}) for (const auto to : {L"real\\", L"link\\"}) {
        const auto own = [&](std::wstring_view name) { return processes::ownProgram(area.path(to + std::wstring(name)), place(from), place(from) / L"data"); };
        MT_CHECK(own(L"mt-core.exe") && own(L"MT-CORE.exe") && own(L"mt.exe") && own(L"engines\\tool.exe") && own(L"data\\engines\\big.exe"));
        MT_CHECK(!own(L"notes.exe"));
    }
    wchar_t before[32768]{};
    GetEnvironmentVariableW(L"MULTITOOL_DATA_DIR", before, 32768);
    SetEnvironmentVariableW(L"MULTITOOL_DATA_DIR", area.path(L"link\\data").c_str());
    const auto reason = neverDelete(area.path(L"real\\data\\engines"));
    SetEnvironmentVariableW(L"MULTITOOL_DATA_DIR", before);
    MT_EQ(reason.value_or(""), "files.error.own_place");
}

MT_TEST(system_processes_are_protected) {
    const auto running = processes::snapshot();
    const auto services = processes::services();
    MT_CHECK(running.size() > 10 && services.known);
    int checked = 0;
    for (const auto& [id, process] : running) {
        const auto name = folded(process.name);
        if (id > 4 && name != L"CSRSS.EXE" && name != L"LSASS.EXE" && name != L"SERVICES.EXE" && name != L"WINLOGON.EXE" && name != L"SVCHOST.EXE" && name != L"EXPLORER.EXE" && name != L"DWM.EXE") continue;
        MT_CHECK(!processes::protection(processes::factsOf(process, running, services)).empty());
        ++checked;
    }
    MT_CHECK(checked > 5);
    MT_EQ(processes::protection(processes::factsOf(running.at(GetCurrentProcessId()), running, services)), "own");
}

MT_TEST(lockers_show_who_holds_a_file_and_a_folder) {
    const Area area;
    const auto file = area.write(L"in\\held");
    area.folder(L"in\\deep");
    const Holding holder(L"hold", file), visitor(L"folder", area.path(L"in\\deep"));
    const auto found = run("file.lockers.find", paths(area, {L"in"}));
    MT_CHECK(holds(found, holder) && holds(found, visitor));
    for (const auto& item : found["items"].asArray()) {
        if (item["id"].asInt() == holder.id) MT_EQ(item["files"].asArray().at(0).asString(), narrow(file));
        if (item["id"].asInt() == visitor.id) MT_EQ(item["files"].asArray().at(0).asString(), area.text(L"in\\deep"));
        MT_EQ(item["exe"].asString(), "file_holder.exe");
        MT_EQ(item["protection"].asString(), "");
        MT_CHECK(item["memory"].asInt() > 0 && !item["closable"].asBool());
    }
    const auto deep = area.write(L"far\\" + std::wstring(120, L'd') + L"\\" + std::wstring(130, L'e') + L"\\f");
    MT_EQ(run("file.lockers.find", paths(area, {L"far"}))["items"].asArray().size(), 0u);
    directSearch() = false;
    const auto older = run("file.lockers.find", paths(area, {L"in"}));
    directSearch() = true;
    MT_CHECK(holds(older, holder) && !holds(older, visitor));
    MT_EQ(older["items"].asArray().at(0)["files"].asArray().at(0).asString(), narrow(file));
}

MT_TEST(lockers_explain_why_nothing_is_deleted) {
    const Area area;
    SetFileAttributesW(area.write(L"fixed").c_str(), FILE_ATTRIBUTE_READONLY);
    const auto held = area.write(L"held");
    const WinHandle lock(CreateFileW(held.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr));
    const auto is = [&](std::wstring_view name, std::vector<std::string> wanted) { MT_CHECK(refusalsOf(area.path(name)) == wanted); };
    is(L"fixed", {"readonly"});
    is(L"held", {"busy"});
    is(L"none", {"gone"});
    is(area.write(L"free").substr(area.path().size() + 1), {});
    MT_CHECK(refusalsOf(L"C:\\Windows").front() == "system");
    const auto deep = area.write(std::wstring(120, L'd') + L"\\" + std::wstring(130, L'e') + L"\\f");
    MT_CHECK(refusalsOf(deep) == std::vector<std::string>{"long"});
    area.write(L"dying");
    const WinHandle dying(CreateFileW(area.path(L"dying").c_str(), DELETE, 7, nullptr, OPEN_EXISTING, 0, nullptr));
    FILE_DISPOSITION_INFO info{TRUE};
    MT_CHECK(SetFileInformationByHandle(dying.get(), FileDispositionInfo, &info, sizeof(info)));
    is(L"dying", {"pending"});
    SetFileAttributesW(area.path(L"fixed").c_str(), FILE_ATTRIBUTE_NORMAL);
}

MT_TEST(lockers_touch_only_what_the_last_search_found) {
    const Area area;
    const auto file = area.write(L"held"), other = area.write(L"other");
    const Holding holder(L"hold", file), stranger(L"hold", other);
    run("file.lockers.find", paths(area, {L"none"}));
    const auto key = [](const Json& answer) { return answer["items"].asArray().at(0)["key"].asString(); };
    MT_EQ(key(run("file.lockers.end", one(holder))), "file.lockers.error.gone");
    run("file.lockers.find", paths(area, {L"held"}));
    MT_EQ(key(run("file.lockers.end", one(stranger))), "file.lockers.error.gone");
    MT_EQ(key(run("file.lockers.close", one(holder))), "file.lockers.error.no_window");
    Json reused = Json::Object{{"items", Json::Array{Json::Object{{"id", static_cast<std::int64_t>(holder.id)}, {"started", "1"}}}}};
    MT_EQ(key(run("file.lockers.end", reused)), "file.lockers.error.gone");
    MT_CHECK(holder.running() && stranger.running());
    MT_CHECK(run("file.lockers.end", one(holder))["items"].asArray().at(0)["closed"].asBool());
    MT_CHECK(!holder.running() && stranger.running());
    Json::Array many;
    for (int i = 0; i < 21; ++i) many.emplace_back(stranger.target());
    MT_EQ(refusal("file.lockers.end", Json::Object{{"items", std::move(many)}}), "file.lockers.error.too_many_programs");
}

MT_TEST(freeing_closes_politely_and_recycles) {
    const Area area;
    const Quick quick;
    const Holding holder(L"polite", area.write(L"held"));
    const auto plan = run("file.lockers.plan", paths(area, {L"held"}));
    MT_EQ(plan["programs"].asArray().size(), 1u);
    MT_EQ(plan["programs"].asArray()[0]["window"].asString(), "Test holder");
    MT_CHECK(plan["programs"].asArray()[0]["closable"].asBool() && plan["blockers"].asArray().empty() && !plan["many"].asBool());
    const auto done = freeing(plan);
    MT_EQ(done["state"].asString(), "done");
    MT_EQ(done["closed"].asArray().size(), 1u);
    MT_CHECK(area.recycled == Names{area.path(L"held")});
    const auto log = readFile(localDataDir() / L"logs" / L"multitool.log").value_or("");
    MT_CHECK(log.find("files.closed.file_holder.exe 0") != log.npos && log.find("files.freed 1") != log.npos && log.find("held") == log.npos);
    MT_CHECK(!holder.running());
    MT_EQ(refusal("file.lockers.free", Json::Object{{"plan", plan["id"]}, {"end", Json::Array{}}, {"many", true}}), "file.lockers.error.expired");
}

MT_TEST(freeing_leaves_a_program_that_does_not_close) {
    const Area area;
    const Quick quick;
    const Holding holder(L"stubborn", area.write(L"held"));
    const auto left = freeing(run("file.lockers.plan", paths(area, {L"held"})));
    MT_EQ(left["state"].asString(), "waiting");
    MT_EQ(left["waiting"].asArray().at(0)["window"].asString(), "Test holder");
    MT_EQ(left["waiting"].asArray().at(0)["started"].asString(), Json(holder.target())["started"].asString());
    MT_CHECK(holder.running() && exists(area.path(L"held")) && area.recycled.empty());
    const auto plan = run("file.lockers.plan", paths(area, {L"held"}));
    MT_EQ(refusal("file.lockers.free", Json::Object{{"plan", plan["id"]}, {"end", Json::Array{holder.target()}}, {"many", false}}), "tools.error.input");
    MT_CHECK(holder.running());
}

MT_TEST(freeing_never_ends_a_windowed_program_with_the_others) {
    const Area area;
    const Quick quick;
    area.write(L"in\\a"), area.write(L"in\\b"), area.write(L"in\\c");
    const Holding hidden(L"hold", area.path(L"in\\a")), other(L"hold", area.path(L"in\\c")), word(L"stubborn", area.path(L"in\\b"));
    auto plan = run("file.lockers.plan", paths(area, {L"in"}));
    MT_EQ(plan["programs"].asArray().size(), 3u);
    const auto part = run("file.lockers.free", Json::Object{{"plan", plan["id"]}, {"end", Json::Array{hidden.target()}}, {"many", false}});
    MT_EQ(part["state"].asString(), "force");
    MT_CHECK(hidden.running() && other.running() && word.running());
    const auto left = freeing(part["plan"], true);
    MT_EQ(left["state"].asString(), "waiting");
    MT_EQ(left["waiting"].asArray().size(), 1u);
    MT_EQ(left["waiting"].asArray()[0]["id"].asInt(), static_cast<std::int64_t>(word.id));
    MT_CHECK(hidden.running() && other.running() && word.running() && area.recycled.empty());
    run("file.lockers.find", paths(area, {L"in"}));
    MT_CHECK(run("file.lockers.end", one(word))["items"].asArray().at(0)["closed"].asBool());
    MT_EQ(freeing(run("file.lockers.plan", paths(area, {L"in"})), true)["state"].asString(), "done");
    MT_CHECK(!hidden.running() && !other.running());
}

MT_TEST(freeing_keeps_what_a_program_saved_while_closing) {
    const Area area;
    const Quick quick;
    const auto changed = [&](const wchar_t* mode, const wchar_t* kind, const wchar_t* name) {
        const Holding holder(mode, area.write(L"in\\held"));
        const auto answer = freeing(run("file.lockers.plan", paths(area, {L"in"})));
        MT_EQ(answer["state"].asString(), "changed");
        MT_EQ(answer["closed"].asArray().size(), 1u);
        const auto& changes = answer["plan"]["changes"].asArray();
        MT_EQ(changes.size(), 1u);
        MT_EQ(changes[0]["kind"].asString(), narrow(kind));
        MT_EQ(changes[0]["path"].asString(), area.text(name));
        MT_CHECK(!holder.running() && area.recycled.empty() && answer["plan"]["programs"].asArray().empty());
        return answer;
    };
    changed(L"writer", L"changed", L"in\\held");
    MT_EQ(area.read(L"in\\held"), "xsaved");
    const auto again = changed(L"adder", L"new", L"in\\held.new");
    MT_EQ(freeing(again["plan"])["state"].asString(), "done");
    MT_CHECK(!exists(area.path(L"in")));
    const Holding single(L"writer", area.write(L"one"));
    MT_EQ(freeing(run("file.lockers.plan", paths(area, {L"one"})))["state"].asString(), "changed");
    MT_CHECK(exists(area.path(L"one")));
}

MT_TEST(freeing_stops_for_a_protected_program_that_would_stay_inside) {
    const Area area;
    const Quick quick;
    const auto open = [&](const std::wstring& path, DWORD share = 7) {
        WinHandle file(CreateFileW(path.c_str(), GENERIC_READ, share, nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr));
        MT_CHECK(file);
        return file;
    };
    const auto blocked = [&](const wchar_t* name) {
        const auto plan = run("file.lockers.plan", paths(area, {name}));
        const auto& list = plan["blockers"].asArray();
        MT_EQ(plan["id"].asString().empty(), !list.empty());
        return list.empty() ? std::string() : list[0]["key"].asString();
    };
    area.write(L"in\\deep"), area.write(L"one");
    const Holding holder(L"polite", area.write(L"in\\held"));
    {
        const auto below = open(area.path(L"in\\deep"));
        MT_EQ(blocked(L"in"), "file.lockers.error.own");
        MT_CHECK(holder.running());
    }
    {
        const auto single = open(area.path(L"one"));
        MT_EQ(blocked(L"one"), "");
        const WinHandle section(CreateFileMappingW(single.get(), nullptr, PAGE_READONLY, 0, 0, nullptr));
        const auto view = MapViewOfFile(section.get(), FILE_MAP_READ, 0, 0, 0);
        MT_CHECK(view != nullptr);
        const auto reason = blocked(L"one");
        UnmapViewOfFile(view);
        MT_EQ(reason, "file.lockers.error.own");
    }
    MT_EQ(blocked(L"in"), "");
}

MT_TEST(freeing_does_not_blame_the_protected_program_for_another_one) {
    const Area area;
    const Quick quick;
    const auto path = area.write(L"held");
    const WinHandle mine(CreateFileW(path.c_str(), GENERIC_READ, 7, nullptr, OPEN_EXISTING, 0, nullptr));
    const Holding holder(L"loose", path);
    const auto plan = run("file.lockers.plan", paths(area, {L"held"}));
    MT_CHECK(plan["blockers"].asArray().empty());
    MT_EQ(plan["watching"].asArray().size(), 1u);
    MT_EQ(freeing(plan, true)["state"].asString(), "done");
    area.write(L"other");
    const WinHandle hard(CreateFileW(area.path(L"other").c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr));
    const Holding second(L"loose", area.path(L"other"));
    const auto answer = freeing(run("file.lockers.plan", paths(area, {L"other"})), true);
    MT_EQ(answer["state"].asString(), "blocked");
    MT_EQ(answer["closed"].asArray().size(), 1u);
    MT_EQ(answer["plan"]["blockers"].asArray().at(0)["key"].asString(), "file.lockers.error.own");
    MT_CHECK(exists(area.path(L"other")));
}

MT_TEST(freeing_explains_a_folder_that_did_not_move) {
    const Area area;
    const Quick quick;
    area.write(L"in\\a");
    const auto usual = recycler();
    recycler() = [](const std::vector<std::wstring>& list, const web::Call&) { return Json::Array{failureOf(list.at(0), ERROR_ACCESS_DENIED)}; };
    const auto done = freeing(run("file.lockers.plan", paths(area, {L"in"})));
    recycler() = usual;
    MT_EQ(done["failed"].asArray().at(0)["key"].asString(), "file.lockers.error.still_open");
}

MT_TEST(lockers_count_the_windows_of_a_program) {
    const Area area;
    const Holding holder(L"crowd", area.write(L"held"));
    const auto item = run("file.lockers.find", paths(area, {L"held"}))["items"].asArray().at(0);
    MT_EQ(item["windows"].asInt(), 7);
    MT_EQ(item["titles"].asArray().size(), 5u);
    MT_CHECK(item["titles"].asArray()[0].asString().starts_with("Window "));
}

MT_TEST(closing_can_be_cancelled_and_tells_what_closed) {
    const Area area;
    const auto both = paths(area, {L"a", L"b"});
    const Holding first(L"stubborn", area.write(L"a")), second(L"polite", area.write(L"b"));
    run("file.lockers.find", both);
    std::stop_source source;
    std::jthread later([&] { Sleep(700); source.request_stop(); });
    const auto answer = run("file.lockers.close", Json::Object{{"items", Json::Array{first.target(), second.target()}}}, source.get_token());
    MT_CHECK(answer["cancelled"].asBool());
    MT_CHECK(!answer["items"].asArray().at(0)["closed"].asBool() && answer["items"].asArray().at(1)["closed"].asBool());
}

MT_TEST(freeing_asks_before_force) {
    const Area area;
    const Quick quick;
    const Holding holder(L"hold", area.write(L"held"));
    const auto plan = run("file.lockers.plan", paths(area, {L"held"}));
    MT_CHECK(!plan["programs"].asArray().at(0)["closable"].asBool());
    const auto refused = freeing(plan);
    MT_EQ(refused["state"].asString(), "force");
    MT_CHECK(holder.running());
    MT_EQ(freeing(refused["plan"], true)["state"].asString(), "done");
    MT_CHECK(!holder.running());
}

MT_TEST(freeing_stops_when_something_changed) {
    const Area area;
    const Quick quick;
    area.write(L"in\\a"), area.write(L"in\\b"), area.folder(L"in\\c");
    const Holding holder(L"polite", area.path(L"in\\a"));
    auto plan = run("file.lockers.plan", paths(area, {L"in"}));
    MT_EQ(plan["files"].asInt(), 2);
    MT_EQ(plan["folders"].asInt(), 2);
    area.write(L"in\\b", "longer");
    auto answer = freeing(plan, true);
    MT_EQ(answer["state"].asString(), "changed");
    const Holding late(L"folder", area.path(L"in\\c"));
    answer = freeing(answer["plan"], true);
    MT_EQ(answer["state"].asString(), "new");
    MT_EQ(answer["plan"]["programs"].asArray().size(), 2u);
    MT_CHECK(holder.running() && late.running() && area.recycled.empty());
    area.write(L"in\\b2");
    MT_CHECK(DeleteFileW(area.path(L"in\\b").c_str()) && MoveFileW(area.path(L"in\\b2").c_str(), area.path(L"in\\b").c_str()));
    MT_EQ(freeing(answer["plan"], true)["state"].asString(), "changed");
    MT_CHECK(holder.running() && late.running());
    plan = run("file.lockers.plan", paths(area, {L"in"}));
    freeingLimits().life = 0;
    Sleep(30);
    MT_EQ(refusal("file.lockers.free", Json::Object{{"plan", plan["id"]}, {"end", Json::Array{}}, {"many", false}}), "file.lockers.error.expired");
    MT_CHECK(holder.running());
}

MT_TEST(freeing_refuses_protected_things) {
    Area area;
    const Quick quick;
    area.write(L"mine");
    const WinHandle own(CreateFileW(area.path(L"mine").c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr));
    const Holding holder(L"polite", area.write(L"held"));
    auto plan = run("file.lockers.plan", paths(area, {L"mine", L"held"}));
    MT_EQ(plan["blockers"].asArray().at(0)["key"].asString(), "file.lockers.error.own");
    MT_EQ(plan["id"].asString(), "");
    MT_CHECK(holder.running());
    const auto key = [](const std::wstring& path) { return neverDelete(path).value_or(""); };
    MT_EQ(key(L"C:\\"), "files.error.drive");
    MT_EQ(key(L"C:\\Windows\\notepad.exe"), "files.error.system");
    MT_EQ(key(executableDir().native()), "files.error.own_place");
    MT_EQ(key(executableDir() / L"mt-core.exe"), "files.error.own_place");
    MT_EQ(key(dataDir().native()), "files.error.own_place");
    MT_EQ(key(folderOf(area.path())), "files.error.own_place");
    MT_CHECK(!key(L"C:\\Users").empty());
    for (const auto& known : knownFolders()) MT_CHECK(!key(known).empty());
    MT_EQ(key(area.path(L"held")), "");
    wchar_t profile[MAX_PATH]{}, roaming[MAX_PATH]{}, local[MAX_PATH]{};
    GetEnvironmentVariableW(L"USERPROFILE", profile, MAX_PATH), GetEnvironmentVariableW(L"APPDATA", roaming, MAX_PATH), GetEnvironmentVariableW(L"LOCALAPPDATA", local, MAX_PATH);
    for (const auto name : {L".ssh", L".ssh\\none", L".gnupg\\none"}) MT_EQ(key(joined(profile, name)), "files.error.secret");
    for (const auto name : {L"Protect\\none", L"Credentials\\none", L"Crypto\\none", L"Vault\\none"}) {
        MT_EQ(key(joined(roaming, L"Microsoft\\" + std::wstring(name))), "files.error.secret");
        MT_EQ(key(joined(local, L"Microsoft\\" + std::wstring(name))), "files.error.secret");
    }
    MT_EQ(key(joined(local, L"Microsoft\\Windows\\none")), "files.error.secret");
    recycleBinFor() = [](const std::wstring&) { return false; };
    MT_EQ(run("file.lockers.plan", paths(area, {L"held"}))["blockers"].asArray().at(0)["key"].asString(), "files.error.no_bin");
}

MT_TEST(freeing_reports_what_could_not_be_recycled) {
    const Area area;
    const Quick quick;
    area.write(L"free");
    const Holding holder(L"polite", area.write(L"held"));
    const auto usual = recycler();
    int attempts = 0;
    recycler() = [&](const std::vector<std::wstring>& list, const web::Call& call) {
        Json::Array failed;
        for (const auto& path : list) {
            if (nameOf(path) == L"held") ++attempts, failed.push_back(failureOf(path, ERROR_SHARING_VIOLATION));
            else usual({path}, call);
        }
        return failed;
    };
    const auto done = freeing(run("file.lockers.plan", paths(area, {L"free", L"held"})));
    recycler() = usual;
    MT_EQ(done["state"].asString(), "done");
    MT_EQ(done["closed"].asArray().size(), 1u);
    MT_EQ(done["removed"].asArray().size(), 1u);
    MT_EQ(done["failed"].asArray().at(0)["key"].asString(), "files.error.in_use");
    MT_CHECK(attempts > 1);
}

MT_TEST(freeing_large_folders_needs_a_second_yes) {
    const Area area;
    const Quick quick;
    for (int i = 0; i < 1001; ++i) area.write(L"in\\" + std::to_wstring(i), "");
    {
        const Holding holder(L"hold", area.path(L"in\\777"));
        const auto items = run("file.lockers.find", paths(area, {L"in"}))["items"].asArray();
        MT_EQ(items.size(), 1u);
        MT_EQ(items[0]["files"].asArray().at(0).asString(), area.text(L"in\\777"));
    }
    const auto plan = run("file.lockers.plan", paths(area, {L"in"}));
    MT_CHECK(plan["many"].asBool());
    MT_EQ(refusal("file.lockers.free", Json::Object{{"plan", plan["id"]}, {"end", Json::Array{}}, {"many", false}}), "file.lockers.error.many");
    MT_EQ(freeing(run("file.lockers.plan", paths(area, {L"in"})), false, true)["state"].asString(), "done");
}

MT_TEST(freeing_can_be_cancelled_while_waiting) {
    const Area area;
    const Quick quick;
    freeingLimits().closing = 5000;
    const Holding holder(L"stubborn", area.write(L"held"));
    const auto plan = run("file.lockers.plan", paths(area, {L"held"}));
    std::stop_source source;
    std::jthread later([&] { Sleep(700); source.request_stop(); });
    const auto answer = run("file.lockers.free", Json::Object{{"plan", plan["id"]}, {"end", Json::Array{}}, {"many", false}}, source.get_token());
    MT_EQ(answer["state"].asString(), "cancelled");
    MT_CHECK(holder.running() && area.recycled.empty());
}

MT_TEST(explorer_is_started_again_when_it_does_not_return) {
    const Area area;
    const auto before = shell();
    DWORD now = 10;
    int started = 0;
    shell() = {[&] { return now; }, [&](DWORD) { return now = 11, ERROR_SUCCESS; }, [&] { return ++started, now = 12, true; }, 100};
    MT_CHECK(run("file.lockers.explorer")["restarted"].asBool());
    MT_EQ(started, 0);
    shell().shutdownAndRestart = [&](DWORD) { return now = 0, ERROR_SUCCESS; };
    MT_CHECK(run("file.lockers.explorer")["restarted"].asBool());
    MT_EQ(started, 1);
    shell().shutdownAndRestart = [&](DWORD) { return ERROR_FAIL_SHUTDOWN; };
    MT_CHECK(!run("file.lockers.explorer")["restarted"].asBool());
    MT_EQ(started, 1);
    shell().shutdownAndRestart = [&](DWORD) { return now = 0, ERROR_SUCCESS; };
    shell().start = [] { return false; };
    MT_EQ(refusal("file.lockers.explorer", {}), "file.lockers.error.no_explorer");
    shell() = before;
}
