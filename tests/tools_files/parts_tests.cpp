#include "area.h"

#include <array>

namespace {

Json cut(const Area& area, int size) { return Json::Object{{"path", area.text(L"f.bin")}, {"size", size}, {"checksum", true}}; }
Json whole(const Area& area, std::wstring_view part, std::wstring_view target) { return Json::Object{{"path", area.text(part)}, {"target", area.text(target)}}; }

}

MT_TEST(parts_are_cut_and_joined) {
    const Area area;
    area.write(L"f.bin", "0123456789");
    MT_EQ(run("file.split.run", cut(area, 3))["parts"].asInt(), 4);
    MT_EQ(area.names().size(), 6u);
    MT_EQ(area.read(L"f.bin.004"), "9");
    const auto found = run("file.join.find", Json::Object{{"path", area.text(L"f.bin.002")}});
    MT_EQ(found["parts"].asArray().size(), 4u);
    MT_CHECK(found["exists"].asBool() && found["checksum"].asBool());
    MT_EQ(refusal("file.join.run", whole(area, L"f.bin.001", L"f.bin")), "files.error.exists");
    const auto result = run("file.join.run", whole(area, L"f.bin.sha256", L"g.bin"));
    MT_CHECK(result["checked"].asBool());
    MT_EQ(area.read(L"g.bin"), "0123456789");
    MT_EQ(refusal("file.split.run", cut(area, 3)), "files.error.exists");
    MT_EQ(refusal("file.split.run", cut(area, 10)), "file.split.error.small");
    MT_EQ(refusal("file.split.run", cut(area, 0)), "file.split.error.small");
}

MT_TEST(parts_that_are_missing_are_named) {
    const Area area;
    area.write(L"f.bin", "0123456789");
    run("file.split.run", cut(area, 3));
    DeleteFileW(area.path(L"f.bin.002").c_str()), DeleteFileW(area.path(L"f.bin.004").c_str());
    const auto found = run("file.join.find", Json::Object{{"path", area.text(L"f.bin.001")}});
    MT_EQ(found["missing"].asArray().size(), 2u);
    MT_EQ(found["missing"].asArray()[1].asString(), "f.bin.004");
    MT_EQ(refusal("file.join.run", whole(area, L"f.bin.001", L"g.bin")), "file.join.error.missing");
    area.write(L"f.bin.002", "xxx"), area.write(L"f.bin.004", "9");
    MT_EQ(refusal("file.join.run", whole(area, L"f.bin.001", L"g.bin")), "file.join.error.checksum");
    MT_CHECK(!exists(area.path(L"g.bin")));
    DeleteFileW(area.path(L"f.bin.sha256").c_str()), DeleteFileW(area.path(L"f.bin.004").c_str());
    MT_CHECK(run("file.join.find", Json::Object{{"path", area.text(L"f.bin.001")}})["uncertain"].asBool());
    MT_EQ(refusal("file.join.find", Json::Object{{"path", area.text(L"f.bin")}}), "file.join.error.part");
}

MT_TEST(sums_are_checked_with_lists) {
    const Area area;
    area.write(L"abc", "abc"), area.write(L"in\\two words", "abc"), area.write(L"bad", "abd");
    const auto sums = run("file.verify.hash", Json::Object{{"paths", Json::Array{area.text(L"abc")}}, {"algorithms", Json::Array{"md5", "sha1", "sha256", "sha512"}}})["items"].asArray().at(0)["sums"];
    MT_EQ(sums["md5"].asString(), "900150983cd24fb0d6963f7d28e17f72");
    MT_EQ(sums["sha1"].asString(), "a9993e364706816aba3e25717850c26c9cd0d89d");
    MT_EQ(sums["sha256"].asString(), "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    area.write(L"list.md5", "\xEF\xBB\xBF; comment\r\n900150983CD24FB0D6963F7D28E17F72 *abc\r\n900150983cd24fb0d6963f7d28e17f72  in/two words\r\n"
        "MD5 (bad) = 900150983cd24fb0d6963f7d28e17f72\r\n900150983cd24fb0d6963f7d28e17f72  none\r\n");
    const auto items = run("file.verify.check", Json::Object{{"list", area.text(L"list.md5")}})["items"].asArray();
    MT_EQ(items.size(), 4u);
    MT_EQ(items[0]["state"].asString(), "same");
    MT_EQ(items[1]["state"].asString(), "same");
    MT_EQ(items[2]["state"].asString(), "different");
    MT_EQ(items[3]["state"].asString(), "missing");
    area.write(L"abc.md5", "900150983cd24fb0d6963f7d28e17f72");
    MT_EQ(run("file.verify.check", Json::Object{{"list", area.text(L"abc.md5")}})["items"].asArray()[0]["state"].asString(), "same");
    MT_EQ(refusal("file.verify.check", Json::Object{{"list", area.text(L"abc")}}), "file.verify.error.list");
}

MT_TEST(files_and_folders_are_compared) {
    const Area area;
    area.write(L"a\\same", "1"), area.write(L"b\\SAME", "1"), area.write(L"a\\x\\size", "12"), area.write(L"b\\x\\size", "1"), area.write(L"a\\text", "abcd"), area.write(L"b\\text", "abXd");
    area.write(L"a\\only"), area.write(L"b\\other");
    const auto result = run("file.verify.compare", Json::Object{{"left", area.text(L"a")}, {"right", area.text(L"b")}});
    MT_EQ(result["same"].asInt(), 1);
    std::string states;
    for (const auto& item : result["items"].asArray()) states += item["name"].asString() + "=" + item["state"].asString() + ";";
    MT_EQ(states, "only=left;text=different;x\\size=different;other=right;");
    const auto files = run("file.verify.compare", Json::Object{{"left", area.text(L"a\\text")}, {"right", area.text(L"b\\text")}});
    MT_EQ(files["items"].asArray()[0]["at"].asInt(), 2);
    MT_EQ(refusal("file.verify.compare", Json::Object{{"left", area.text(L"a")}, {"right", area.text(L"b\\text")}}), "file.verify.error.kinds");
}
