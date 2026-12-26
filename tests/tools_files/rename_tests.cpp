#include "area.h"
#include "names.h"

namespace {

Json renames(const Area& area, std::initializer_list<std::pair<std::wstring_view, std::wstring_view>> list) {
    Json::Array items;
    for (const auto& [from, to] : list) items.push_back(Json::Object{{"path", area.text(from)}, {"name", narrow(to)}});
    return Json::Object{{"items", std::move(items)}};
}

std::string problemOf(const Json& result, std::size_t index) {
    for (const auto& item : result["problems"].asArray()) if (item["index"].asInt() == static_cast<std::int64_t>(index)) return item["problem"].asString();
    return {};
}

using Names = std::vector<std::wstring>;

}

MT_TEST(rename_checks_names) {
    MT_EQ(nameProblem(L"a.txt"), "");
    MT_EQ(nameProblem(L""), "empty");
    MT_EQ(nameProblem(L".."), "empty");
    MT_EQ(nameProblem(L"a?b"), "symbols");
    MT_EQ(nameProblem(L"a\tb"), "symbols");
    MT_EQ(nameProblem(L"a."), "ending");
    MT_EQ(nameProblem(L"a "), "ending");
    MT_EQ(nameProblem(L"con"), "reserved");
    MT_EQ(nameProblem(L"Nul.tar.gz"), "reserved");
    MT_EQ(nameProblem(L"COM\u00b9.txt"), "reserved");
    MT_EQ(nameProblem(L"COM10"), "");
    MT_EQ(nameProblem(L"console"), "");
    MT_EQ(nameProblem(std::wstring(256, L'a')), "long");
}

MT_TEST(rename_swaps_and_moves_along_a_chain_and_returns) {
    const Area area;
    area.write(L"a", "a"), area.write(L"b", "b"), area.write(L"c", "c"), area.write(L"1", "1"), area.write(L"2", "2");
    const auto result = run("file.rename.apply", renames(area, {{L"a", L"b"}, {L"b", L"c"}, {L"c", L"a"}, {L"1", L"2"}, {L"2", L"3"}}));
    MT_EQ(result["done"].asInt(), 5);
    MT_EQ(area.names(), (Names{L"2", L"3", L"a", L"b", L"c"}));
    MT_EQ(area.read(L"b") + area.read(L"c") + area.read(L"a") + area.read(L"2") + area.read(L"3"), "abc12");
    const auto info = run("file.rename.undo_info");
    MT_EQ(info["count"].asInt(), 5);
    const auto back = run("file.rename.undo", Json::Object{{"id", info["id"]}});
    MT_CHECK(back["failed"].asArray().empty());
    MT_EQ(area.names(), (Names{L"1", L"2", L"a", L"b", L"c"}));
    MT_EQ(area.read(L"a") + area.read(L"b") + area.read(L"c") + area.read(L"1") + area.read(L"2"), "abc12");
    MT_CHECK(run("file.rename.undo_info")["id"].isNull());
}

MT_TEST(rename_changes_only_the_case) {
    const Area area;
    area.write(L"photo.JPG");
    MT_EQ(run("file.rename.apply", renames(area, {{L"photo.JPG", L"Photo.jpg"}}))["done"].asInt(), 1);
    MT_EQ(area.names(), (Names{L"Photo.jpg"}));
    run("file.rename.undo", Json::Object{{"id", run("file.rename.undo_info")["id"]}});
    MT_EQ(area.names(), (Names{L"photo.JPG"}));
}

MT_TEST(rename_marks_clashes_and_never_replaces) {
    const Area area;
    area.write(L"a", "a"), area.write(L"b", "b"), area.write(L"c", "c"), area.write(L"busy", "busy"), area.write(L"d", "d");
    const auto input = renames(area, {{L"a", L"X"}, {L"b", L"x"}, {L"c", L"BUSY"}, {L"d", L"c"}});
    const auto check = run("file.rename.check", input);
    MT_EQ(problemOf(check, 0), "clash");
    MT_EQ(problemOf(check, 1), "clash");
    MT_EQ(problemOf(check, 2), "exists");
    MT_EQ(problemOf(check, 3), "exists");
    MT_EQ(run("file.rename.apply", input)["done"].asInt(), 0);
    MT_EQ(area.names(), (Names{L"a", L"b", L"busy", L"c", L"d"}));
    MT_EQ(problemOf(run("file.rename.check", renames(area, {{L"a", L"..\\a"}})), 0), "symbols");
    MT_EQ(problemOf(run("file.rename.check", renames(area, {{L"none", L"z"}})), 0), "missing");
    MT_CHECK(run("file.rename.undo_info")["id"].isNull());
}

MT_TEST(rename_works_beyond_260_characters) {
    const Area area;
    std::wstring deep;
    for (int i = 0; i < 4; ++i) deep += std::wstring(90, static_cast<wchar_t>(L'a' + i)) + L"\\";
    area.write(deep + L"one.txt", "1"), area.write(deep + L"two.txt", "2");
    MT_CHECK(area.path(deep).size() > 300);
    MT_EQ(run("file.rename.apply", renames(area, {{deep + L"one.txt", L"two.txt"}, {deep + L"two.txt", L"one.txt"}}))["done"].asInt(), 2);
    MT_EQ(area.read(deep + L"one.txt"), "2");
    const auto list = run("file.rename.list", Json::Object{{"paths", Json::Array{area.text()}}, {"contents", "all"}});
    MT_EQ(list["items"].asArray().size(), 2u);
}

MT_TEST(rename_takes_a_folder_with_the_files_in_it) {
    const Area area;
    area.write(L"old\\a.txt");
    const auto result = run("file.rename.apply", renames(area, {{L"old", L"new"}, {L"old\\a.txt", L"b.txt"}}));
    MT_EQ(result["done"].asInt(), 2);
    MT_EQ(area.names(L"new"), (Names{L"b.txt"}));
    MT_EQ(result["paths"].asArray()[1].asString(), area.text(L"new\\b.txt"));
    MT_CHECK(run("file.rename.undo", Json::Object{{"id", run("file.rename.undo_info")["id"]}})["failed"].asArray().empty());
    MT_EQ(area.names(L"old"), (Names{L"a.txt"}));
}

MT_TEST(rename_undo_keeps_what_cannot_be_returned) {
    const Area area;
    area.write(L"a", "a"), area.write(L"b", "b");
    run("file.rename.apply", renames(area, {{L"a", L"a1"}, {L"b", L"b1"}}));
    area.write(L"a", "another");
    const auto id = run("file.rename.undo_info")["id"];
    const auto result = run("file.rename.undo", Json::Object{{"id", id}});
    MT_EQ(result["done"].asInt(), 1);
    MT_EQ(result["failed"].asArray().at(0)["key"].asString(), "files.error.exists");
    MT_EQ(area.read(L"a"), "another");
    MT_EQ(run("file.rename.undo_info")["count"].asInt(), 1);
    DeleteFileW(area.path(L"a").c_str());
    MT_EQ(run("file.rename.undo", Json::Object{{"id", id}})["done"].asInt(), 1);
    MT_EQ(area.read(L"a"), "a");
    MT_EQ(refusal("file.rename.undo", Json::Object{{"id", "..\\settings"}}), "files.error.no_undo");
}

MT_TEST(rename_leaves_system_places_alone) {
    MT_EQ(refusal("file.rename.apply", Json::Object{{"items", Json::Array{Json::Object{{"path", "C:\\Windows\\System32\\none"}, {"name", "x"}}}}}), "files.error.system");
    MT_CHECK(systemPlace(L"D:\\$RECYCLE.BIN\\x", Care::Read));
    MT_CHECK(!systemPlace(L"D:\\Windowsill", Care::Change));
}
