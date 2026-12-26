#include "area.h"
#include "clean_temp.h"
#include "cleaning.h"

#include <algorithm>
#include <cstring>
#include <objbase.h>
#include <thread>

namespace {

using Names = std::vector<std::wstring>;

Json undo(const std::string& tool) { return run(tool + ".undo", Json::Object{{"id", run(tool + ".undo_info")["id"]}}); }

struct Child {
    WinHandle process;
    explicit Child(const std::wstring& program, HANDLE output = nullptr) {
        STARTUPINFOW startup{sizeof(startup)};
        if (output) startup.dwFlags = STARTF_USESTDHANDLES, startup.hStdOutput = output;
        PROCESS_INFORMATION info{};
        auto command = L"\"" + program + L"\" -n 60 127.0.0.1";
        MT_CHECK(CreateProcessW(nullptr, command.data(), nullptr, nullptr, output != nullptr, CREATE_NO_WINDOW, nullptr, nullptr, &startup, &info));
        process.reset(info.hProcess);
        CloseHandle(info.hThread);
    }
    ~Child() { TerminateProcess(process.get(), 0), WaitForSingleObject(process.get(), 5000); }
    bool running() const { return WaitForSingleObject(process.get(), 0) == WAIT_TIMEOUT; }
};

std::wstring pingPath() {
    wchar_t folder[MAX_PATH]{};
    GetSystemDirectoryW(folder, MAX_PATH);
    return joined(folder, L"PING.EXE");
}

Json moving(const Area& area, std::wstring_view from, std::wstring_view to, const char* action = "move") {
    return Json::Object{{"items", Json::Array{Json::Object{{"path", area.text(from)}, {"to", area.text(to)}, {"action", action}}}}};
}

}

MT_TEST(empty_search_leaves_repositories_and_hidden_folders) {
    const Area area;
    area.folder(L"work\\.git\\refs\\tags"), area.write(L"work\\.git\\HEAD"), area.folder(L"hidden\\in"), area.folder(L"plain\\in");
    area.folder(L"bare.git\\refs\\tags"), area.folder(L"bare.git\\objects"), area.write(L"bare.git\\HEAD");
    SetFileAttributesW(area.path(L"hidden").c_str(), FILE_ATTRIBUTE_HIDDEN);
    const auto items = run("file.empty_folders.find", Json::Object{{"folders", Json::Array{area.text()}}})["items"].asArray();
    MT_EQ(items.size(), 1u);
    MT_EQ(items[0]["path"].asString(), area.text(L"plain"));
    MT_EQ(run("file.empty_folders.find", Json::Object{{"folders", Json::Array{area.text(L"work\\.git\\refs")}}})["items"].asArray().size(), 0u);
    const auto result = run("file.empty_folders.recycle", Json::Object{{"folders", Json::Array{area.text()}}, {"items", Json::Array{area.text(L"work\\.git\\refs"), area.text(L"hidden"), area.text(L"hidden\\in")}}});
    MT_EQ(result["failed"].asArray().size(), 3u);
}

MT_TEST(cleaning_leaves_a_running_program_and_its_folder) {
    Area area;
    const auto before = tempHooks();
    tempHooks() = {[&] { return std::vector<TempPlace>{{"user", {area.path(L"temp")}, {}}}; }, [] { return std::pair<std::uint64_t, std::uint64_t>{}; }, [] { return true; }};
    area.write(L"temp\\app\\data\\old"), area.write(L"temp\\readonly\\old"), area.write(L"temp\\free\\old");
    for (const auto name : {L"temp\\app\\ping.exe", L"temp\\readonly\\ping.exe"}) MT_CHECK(CopyFileW(pingPath().c_str(), area.path(name).c_str(), TRUE));
    for (const auto name : {L"temp\\app\\data\\old", L"temp\\app\\data", L"temp\\app\\ping.exe", L"temp\\app", L"temp\\readonly\\old", L"temp\\readonly\\ping.exe", L"temp\\readonly", L"temp\\free\\old", L"temp\\free"}) setAge(area.path(name), 48);
    SetFileAttributesW(area.path(L"temp\\readonly\\ping.exe").c_str(), FILE_ATTRIBUTE_READONLY);
    {
        const Child first(area.path(L"temp\\app\\ping.exe")), second(area.path(L"temp\\readonly\\ping.exe"));
        Sleep(300);
        MT_CHECK(first.running() && second.running());
        run("file.clean_temp.clean", Json::Object{{"ids", Json::Array{"user"}}, {"permanent", true}});
        MT_CHECK(!exists(area.path(L"temp\\free")));
        MT_CHECK(exists(area.path(L"temp\\app\\data\\old")));
        MT_CHECK(exists(area.path(L"temp\\readonly\\old")));
    }
    SetFileAttributesW(area.path(L"temp\\readonly\\ping.exe").c_str(), FILE_ATTRIBUTE_NORMAL);
    tempHooks() = before;
}

MT_TEST(undo_waits_for_a_place_that_is_away) {
    const Area area;
    area.write(L"a", "1"), area.write(L"c", "2");
    run("file.rules.apply", Json::Object{{"items", Json::Array{Json::Object{{"path", area.text(L"a")}, {"to", area.text(L"out\\a")}, {"action", "move"}}, Json::Object{{"path", area.text(L"c")}, {"to", area.text(L"out\\c")}, {"action", "copy"}}}}});
    MT_CHECK(MoveFileW(area.path(L"out").c_str(), area.path(L"away").c_str()));
    MT_EQ(undo("file.rules")["done"].asInt(), 0);
    MT_CHECK(MoveFileW(area.path(L"away").c_str(), area.path(L"out").c_str()));
    MT_EQ(undo("file.rules")["done"].asInt(), 2);
    MT_EQ(area.names(), (Names{L"a", L"c"}));
}

MT_TEST(undo_keeps_a_journal_that_did_nothing) {
    const Area area;
    area.write(L"a", "1");
    run("file.sort.apply", moving(area, L"a", L"out\\a"));
    MT_CHECK(MoveFileW(area.path(L"out\\a").c_str(), area.path(L"elsewhere").c_str()));
    MT_EQ(undo("file.sort")["done"].asInt(), 0);
    area.folder(L"out");
    MT_CHECK(MoveFileW(area.path(L"elsewhere").c_str(), area.path(L"out\\a").c_str()));
    MT_EQ(undo("file.sort")["done"].asInt(), 1);
}

MT_TEST(sum_lists_open_nothing_outside_their_folder) {
    const Area area;
    const std::string sum = "900150983cd24fb0d6963f7d28e17f72";
    area.write(L"in\\abc", "abc"), area.write(L"abc", "abc"), area.folder(L"real"), area.write(L"real\\abc", "abc");
    makeJunction(area.path(L"in\\way"), area.path(L"real"));
    std::string text = sum + " *abc\n" + sum + " *./abc\n";
    const std::vector<std::string> bad{area.text(L"abc"), "\\\\192.0.2.1\\share\\abc", "//192.0.2.1/share/abc", "\\\\?\\" + area.text(L"abc"), "C:abc", "\\abc", "..\\abc", "x\\..\\..\\abc", "abc:stream", "abc::$DATA", "NUL", "way\\abc"};
    for (const auto& name : bad) text += sum + " *" + name + "\n";
    area.write(L"in\\list.md5", text);
    const auto items = run("file.verify.check", Json::Object{{"list", area.text(L"in\\list.md5")}})["items"].asArray();
    MT_EQ(items.size(), bad.size() + 2);
    MT_EQ(items[0]["state"].asString() + items[1]["state"].asString(), "samesame");
    for (std::size_t i = 0; i < bad.size(); ++i) MT_EQ(bad[i] + "=" + items[i + 2]["state"].asString(), bad[i] + "=refused");
}

MT_TEST(sum_lists_may_be_in_the_system_code_page) {
    const Area area;
    char name[16]{};
    MT_CHECK(WideCharToMultiByte(CP_ACP, 0, L"\u0439\u00e9", 2, name, 16, nullptr, nullptr) > 0);
    wchar_t back[16]{};
    MultiByteToWideChar(CP_ACP, 0, name, -1, back, 16);
    area.write(back, "abc");
    area.write(L"list.md5", std::string("900150983cd24fb0d6963f7d28e17f72 *") + name + "\n");
    MT_EQ(run("file.verify.check", Json::Object{{"list", area.text(L"list.md5")}})["items"].asArray().at(0)["state"].asString(), "same");
}

MT_TEST(system_places_are_seen_through_other_names) {
    const Area area;
    const struct Way {
        std::wstring path;
        explicit Way(std::wstring name) : path(std::move(name)) { makeJunction(path, L"C:\\Windows"); }
        ~Way() { RemoveDirectoryW(path.c_str()); }
    } way(area.path(L"way"));
    MT_CHECK(systemPlace(area.path(L"way\\Temp\\new\\file"), Care::Read));
    MT_CHECK(systemPlace(L"\\\\localhost\\C$\\Windows\\x", Care::Read));
    MT_CHECK(systemPlace(L"\\\\127.0.0.1\\c$\\Windows", Care::Read));
    wchar_t programs[MAX_PATH]{}, brief[MAX_PATH]{};
    GetEnvironmentVariableW(L"ProgramFiles", programs, MAX_PATH);
    if (GetShortPathNameW(programs, brief, MAX_PATH) && std::wstring_view(brief).find(L'~') != std::wstring_view::npos) MT_CHECK(systemPlace(joined(brief, L"x\\y"), Care::Change));
    MT_CHECK(!systemPlace(area.path(L"plain\\file"), Care::Change));
    area.write(L"list.txt");
    MT_EQ(refusal("file.listing.save", Json::Object{{"path", area.text(L"way\\mt-test-never.txt")}, {"text", "x"}}), "files.error.system");
}

MT_TEST(parts_that_start_from_zero_are_joined) {
    const Area area;
    area.write(L"f.000", "01"), area.write(L"f.001", "23"), area.write(L"f.002", "4");
    MT_EQ(run("file.join.find", Json::Object{{"path", area.text(L"f.001")}})["parts"].asArray().size(), 3u);
    run("file.join.run", Json::Object{{"path", area.text(L"f.000")}, {"target", area.text(L"whole")}});
    MT_EQ(area.read(L"whole"), "01234");
    DeleteFileW(area.path(L"f.001").c_str());
    MT_EQ(run("file.join.find", Json::Object{{"path", area.text(L"f.000")}})["missing"].asArray().at(0).asString(), "f.001");
}

MT_TEST(duplicates_check_the_page_and_the_content_again) {
    const Area area;
    for (const auto name : {L"a", L"b", L"c", L"d"}) area.write(name, "same");
    const auto file = [&](std::wstring_view name) {
        const auto entry = *describe(area.path(name));
        return Json::Object{{"path", area.text(name)}, {"size", entry.size}, {"modified", milliseconds(entry.modified)}};
    };
    const auto group = [&](std::wstring_view keep, std::wstring_view remove) { return Json::Object{{"keep", Json::Array{file(keep)}}, {"remove", Json::Array{file(remove)}}}; };
    const auto crossed = run("file.duplicates.recycle", Json::Object{{"groups", Json::Array{group(L"a", L"b"), group(L"b", L"a")}}});
    MT_EQ(crossed["failed"].asArray().size(), 2u);
    const auto time = describe(area.path(L"d"))->modified;
    area.write(L"d", "sama");
    {
        const WinHandle handle(CreateFileW(area.path(L"d").c_str(), FILE_WRITE_ATTRIBUTES, 7, nullptr, OPEN_EXISTING, 0, nullptr));
        const auto old = filetime(time);
        SetFileTime(handle.get(), nullptr, nullptr, &old);
    }
    const auto changed = run("file.duplicates.recycle", Json::Object{{"groups", Json::Array{group(L"c", L"d")}}});
    MT_EQ(changed["failed"].asArray().size(), 1u);
    MT_CHECK(area.recycled.empty());
}

MT_TEST(dates_changed_later_are_not_undone) {
    const Area area;
    area.write(L"a"), area.write(L"b");
    const auto before = *describe(area.path(L"b"));
    const auto item = [&](std::wstring_view name) { return Json::Object{{"path", area.text(name)}, {"modified", 1000000000000}}; };
    run("file.dates.apply", Json::Object{{"items", Json::Array{item(L"a"), item(L"b")}}});
    setAge(area.path(L"a"), 5);
    const auto now = describe(area.path(L"a"))->modified;
    const auto result = undo("file.dates");
    MT_EQ(result["done"].asInt(), 1);
    MT_EQ(result["failed"].asArray().at(0)["key"].asString(), "files.error.changed_since");
    MT_EQ(describe(area.path(L"a"))->modified, now);
    MT_EQ(describe(area.path(L"b"))->modified, before.modified);
}

MT_TEST(size_comes_from_the_file_and_not_from_the_folder) {
    const Area area;
    area.write(L"a", "1");
    MT_CHECK(CreateHardLinkW(area.path(L"b").c_str(), area.path(L"a").c_str(), nullptr));
    const WinHandle file(CreateFileW(area.path(L"a").c_str(), GENERIC_WRITE, 7, nullptr, OPEN_EXISTING, 0, nullptr));
    DWORD done = 0;
    WriteFile(file.get(), "12345", 5, &done, nullptr);
    MT_EQ(describe(area.path(L"b"))->size, 5u);
}

MT_TEST(free_names_stay_within_the_limit_and_stop) {
    const Area area;
    const auto name = std::wstring(251, L'a') + L".txt";
    area.write(name), area.write(L"to\\" + name);
    const Json input = Json::Object{{"items", Json::Array{Json::Object{{"path", area.text(name)}, {"folder", area.text(L"to")}, {"action", "move"}}}}};
    const auto to = wide(run("file.sort.plan", input)["items"].asArray().at(0)["to"].asString());
    MT_EQ(nameOf(to).size(), 255u);
    MT_CHECK(to.ends_with(L" (2).txt"));
}

MT_TEST(recycling_never_takes_a_neighbour_with_a_similar_name) {
    const Area area;
    MT_CHECK(SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED)));
    area.write(L"Photos\\keep"), area.write(L"a.txt"), area.write(L"plain folder\\x");
    std::filesystem::create_directories(extended(area.path(L"Photos ")));
    area.write(L"a.txt."), area.write(L"in.\\file"), area.folder(L"in"), area.write(L"in\\file");
    MT_EQ(shellPath(area.path(L"a.txt")).value_or(L""), area.path(L"a.txt"));
    MT_CHECK(shellPath(area.path(L"plain folder")));
    for (const auto name : {L"Photos ", L"a.txt.", L"in.\\file"}) {
        const auto seen = shellPath(area.path(name));
        if (!seen) continue;
        const WinHandle file(CreateFileW(seen->c_str(), 0, 7, nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr));
        MT_CHECK(file && identity(file.get()) == identity(area.path(name)));
    }
    const auto deep = area.write(std::wstring(120, L'd') + L"\\" + std::wstring(120, L'e') + L"\\file");
    if (const auto seen = shellPath(deep)) MT_CHECK(seen->size() < MAX_PATH);
    CoUninitialize();
}

MT_TEST(known_folders_are_never_empty) {
    const Area area;
    const auto before = knownFolders();
    MT_CHECK(before.size() > 20);
    knownFolders() = {area.path(L"My\\Documents")};
    area.folder(L"My\\Documents"), area.write(L"My\\Documents\\desktop.ini"), area.folder(L"other");
    const auto items = run("file.empty_folders.find", Json::Object{{"folders", Json::Array{area.text()}}, {"leftovers", true}})["items"].asArray();
    const auto refused = run("file.empty_folders.recycle", Json::Object{{"folders", Json::Array{area.text()}}, {"items", Json::Array{area.text(L"My\\Documents"), area.text(L"My")}}, {"leftovers", true}});
    knownFolders() = before;
    MT_EQ(items.size(), 1u);
    MT_EQ(items[0]["path"].asString(), area.text(L"other"));
    MT_EQ(refused["failed"].asArray().size(), 2u);
    wchar_t data[MAX_PATH]{};
    GetEnvironmentVariableW(L"LOCALAPPDATA", data, MAX_PATH);
    MT_CHECK(foreignData(joined(data, L"x"), folderOf(folderOf(data))) && !foreignData(joined(data, L"x\\y"), joined(data, L"x")));
}

MT_TEST(unknown_files_count_as_the_same) {
    const Area area;
    area.write(L"a"), area.write(L"b");
    MT_CHECK(CreateHardLinkW(area.path(L"c").c_str(), area.path(L"a").c_str(), nullptr));
    MT_CHECK(sameFile(area.path(L"a"), area.path(L"none")));
    MT_CHECK(!sameFile(area.path(L"a"), area.path(L"b")) && sameFile(area.path(L"a"), area.path(L"c")));
    const auto brief = [&](std::wstring_view name) { return identity(openForReading(area.path(name)).get(), true); };
    MT_CHECK(brief(L"a") && brief(L"a") == brief(L"c") && brief(L"a") != brief(L"b"));
}

namespace {

struct Pretend {
    explicit Pretend(bool plain = false) { pretended() = {true, plain}; }
    ~Pretend() { pretended() = {}; }
};

}

MT_TEST(moving_to_another_disk_keeps_everything) {
    const Area area;
    const Pretend other;
    area.write(L"a", std::string(3000000, 'q')), area.write(L"a:note", "extra");
    setAge(area.path(L"a"), 30);
    SetFileAttributesW(area.path(L"a").c_str(), FILE_ATTRIBUTE_READONLY | FILE_ATTRIBUTE_HIDDEN);
    const auto before = *describe(area.path(L"a"));
    MT_EQ(run("file.sort.apply", moving(area, L"a", L"out\\a"))["moved"].asInt(), 1);
    MT_EQ(area.names(), (Names{L"out"}));
    MT_EQ(area.names(L"out"), (Names{L"a"}));
    const auto after = *describe(area.path(L"out\\a"));
    MT_EQ(after.size, before.size);
    MT_EQ(after.modified, before.modified);
    MT_EQ(after.created, before.created);
    MT_EQ(after.attributes & ~FILE_ATTRIBUTE_ARCHIVE, before.attributes);
    MT_EQ(area.read(L"out\\a:note"), "extra");
    MT_EQ(undo("file.sort")["done"].asInt(), 1);
    MT_EQ(area.names(), (Names{L"a"}));
    MT_EQ(describe(area.path(L"a"))->attributes & ~FILE_ATTRIBUTE_ARCHIVE, before.attributes);
    SetFileAttributesW(area.path(L"a").c_str(), FILE_ATTRIBUTE_NORMAL);
}

MT_TEST(undo_moves_only_the_file_it_moved) {
    const Area area;
    const auto attempt = [&](std::wstring_view name, bool replace) {
        const auto to = L"out\\" + std::wstring(name);
        area.write(name, "mine");
        MT_EQ(run("file.sort.apply", moving(area, name, to))["moved"].asInt(), 1);
        if (replace) {
            area.write(L"other", "theirs");
            MT_CHECK(MoveFileExW(area.path(L"other").c_str(), area.path(to).c_str(), MOVEFILE_REPLACE_EXISTING));
        }
        const auto result = undo("file.sort");
        MT_EQ(result["done"].asInt(), replace ? 0 : 1);
        if (!replace) return;
        MT_EQ(result["failed"].asArray().at(0)["key"].asString(), "files.error.changed_since");
        MT_EQ(area.read(to), "theirs");
        MT_CHECK(!exists(area.path(name)));
        MT_CHECK(DeleteFileW(area.path(to).c_str()));
    };
    attempt(L"a", true), attempt(L"b", false);
    const Pretend other;
    attempt(L"c", true), attempt(L"d", false);
}

MT_TEST(moving_to_another_disk_fails_without_traces) {
    const Area area;
    const auto key = [&](const Json& input) {
        const auto result = run("file.sort.apply", input);
        return result["moved"].asInt() ? std::string("moved") : result["failed"].asArray().at(0)["key"].asString();
    };
    area.write(L"a", "1"), area.write(L"a:note", "extra"), area.write(L"mark", "2"), area.write(L"mark:Zone.Identifier", "3"), area.write(L"taken", "4"), area.write(L"out\\taken", "5"), area.write(L"held", "6");
    {
        const Pretend plain(true);
        MT_EQ(key(moving(area, L"a", L"out\\a")), "files.error.streams");
        MT_EQ(key(moving(area, L"mark", L"out\\mark")), "moved");
    }
    const Pretend other;
    MT_EQ(key(moving(area, L"taken", L"out\\taken")), "files.error.exists");
    {
        const WinHandle held(CreateFileW(area.path(L"held").c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr));
        MT_EQ(key(moving(area, L"held", L"out\\held")), "files.error.in_use");
    }
    MT_CHECK(CopyFileW(pingPath().c_str(), area.path(L"ping.exe").c_str(), TRUE));
    {
        const Child running(area.path(L"ping.exe"));
        MT_CHECK(key(moving(area, L"ping.exe", L"out\\ping.exe")) != "moved");
        MT_CHECK(exists(area.path(L"ping.exe")));
    }
    MT_EQ(area.names(L"out"), (Names{L"mark", L"taken"}));
    MT_EQ(area.read(L"out\\taken"), "5");
    std::stop_source source;
    source.request_stop();
    web::Call call{source.get_token(), [](const Json&) {}};
    std::string stopped;
    try { transfer(area.path(L"a"), area.path(L"out\\a"), call, true); } catch (const web::ToolError& error) { stopped = error.key; }
    MT_EQ(stopped, "tools.error.cancelled");
}

MT_TEST(moving_to_another_disk_can_be_stopped_midway) {
    const Area area;
    const Pretend other;
    area.write(L"big", std::string(60000000, 'x')), area.folder(L"out");
    std::stop_source source;
    std::jthread later([&] { Sleep(15); source.request_stop(); });
    const auto result = run("file.sort.apply", moving(area, L"big", L"out\\big"), source.get_token());
    if (result["moved"].asInt()) return;
    MT_CHECK(result["cancelled"].asBool());
    MT_CHECK(area.names(L"out").empty());
    MT_EQ(describe(area.path(L"big"))->size, 60000000u);
}

MT_TEST(a_place_that_is_not_there_is_reported) {
    const Area area;
    area.write(L"a");
    const auto drives = GetLogicalDrives();
    char letter = 'Z';
    while (letter > 'D' && (drives >> (letter - 'A') & 1)) --letter;
    if (letter == 'D') return;
    const Json input = Json::Object{{"items", Json::Array{Json::Object{{"path", area.text(L"a")}, {"folder", std::string(1, letter) + ":\\none"}, {"action", "move"}}}}};
    MT_EQ(run("file.sort.plan", input)["items"].asArray().at(0)["problem"].asString(), "unavailable");
}
