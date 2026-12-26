#include "area.h"
#include "clean_temp.h"

#include <algorithm>
#include <cstring>

namespace {

using Names = std::vector<std::wstring>;

Json undo(const std::string& tool) { return run(tool + ".undo", Json::Object{{"id", run(tool + ".undo_info")["id"]}}); }

std::string exif(const std::string& date, bool big) {
    std::string text;
    const auto number = [&](std::uint32_t value, int size) { for (int i = 0; i < size; ++i) text += static_cast<char>(value >> (big ? 8 * (size - 1 - i) : 8 * i)); };
    const auto entry = [&](int tag, int type, int count, std::uint32_t value) { number(tag, 2), number(type, 2), number(count, 4), number(value, 4); };
    text = big ? "MM" : "II";
    number(42, 2), number(8, 4);
    number(1, 2), entry(0x8769, 4, 1, 26), number(0, 4);
    number(1, 2), entry(0x9003, 2, 20, 44), number(0, 4);
    return text + date + '\0';
}

std::string jpeg(const std::string& tiff) {
    const auto length = tiff.size() + 8;
    std::string text = "\xFF\xD8\xFF\xE0";
    text += std::string("\0\4ab", 4) + "\xFF\xE1";
    text += static_cast<char>(length >> 8);
    text += static_cast<char>(length & 255);
    return text + std::string("Exif\0\0", 6) + tiff + "\xFF\xDA";
}

void age(const std::wstring& path, int hours) {
    const WinHandle file(CreateFileW(extended(path).c_str(), FILE_WRITE_ATTRIBUTES, 7, nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr));
    const auto time = filetime(nowTicks() - hours * 36000000000LL);
    MT_CHECK(SetFileTime(file.get(), &time, nullptr, &time));
}

}

MT_TEST(dates_are_read_from_pictures_and_films) {
    const Area area;
    MT_EQ(shotDate(area.write(L"a.jpg", jpeg(exif("2024:05:06 07:08:09", false)))), "2024-05-06T07:08:09");
    MT_EQ(shotDate(area.write(L"b.JPG", jpeg(exif("2024:05:06 07:08:09", true)))), "2024-05-06T07:08:09");
    MT_EQ(shotDate(area.write(L"c.dng", exif("2024:05:06 07:08:09", false))), "2024-05-06T07:08:09");
    MT_EQ(shotDate(area.write(L"d.heic", std::string(1000, 'x') + exif("2024:05:06 07:08:09", true))), "2024-05-06T07:08:09");
    MT_EQ(shotDate(area.write(L"e.jpg", jpeg(exif("0000:00:00 00:00:00", false)))), "");
    const auto good = jpeg(exif("2024:05:06 07:08:09", false));
    for (std::size_t size = 0; size < good.size() - 3; ++size) MT_EQ(shotDate(area.write(L"f.jpg", good.substr(0, size))), "");
    std::string film = std::string("\0\0\0\x08" "ftyp\0\0\0\x28moov\0\0\0\x20mvhd\0\0\0\0", 28) + "\xE2\x5E\x32\x59" + std::string(16, '\0');
    MT_EQ(shotDate(area.write(L"g.mp4", film)), "2024-05-06T07:08:09Z");
    MT_EQ(shotDate(area.write(L"h.mp4", std::string(64, '\0'))), "");
}

MT_TEST(dates_change_only_what_is_asked_and_return) {
    const Area area;
    const auto path = area.write(L"a");
    age(path, 100);
    const auto before = *describe(path);
    const auto result = run("file.dates.apply", Json::Object{{"items", Json::Array{Json::Object{{"path", area.text(L"a")}, {"modified", 1000000000000}},
        Json::Object{{"path", area.text(L"none")}, {"modified", 1}}, Json::Object{{"path", area.text(L"a")}, {"created", -99999999999999999}}}}});
    MT_EQ(result["done"].asInt(), 1);
    MT_EQ(result["failed"].asArray().size(), 2u);
    const auto after = *describe(path);
    MT_EQ(milliseconds(after.modified), 1000000000000);
    MT_EQ(after.created, before.created);
    MT_EQ(undo("file.dates")["done"].asInt(), 1);
    MT_EQ(describe(path)->modified, before.modified);
}

MT_TEST(sorting_numbers_clashes_and_returns_with_folders) {
    const Area area;
    area.write(L"a.txt", "1"), area.write(L"in\\a.txt", "2"), area.write(L"to\\a.txt", "0");
    const auto item = [&](std::wstring_view path, std::wstring_view folder) { return Json::Object{{"path", area.text(path)}, {"folder", area.text(folder)}, {"action", "move"}}; };
    const auto plan = run("file.sort.plan", Json::Object{{"items", Json::Array{item(L"a.txt", L"to"), item(L"in\\a.txt", L"to"), item(L"to\\a.txt", L"to"), item(L"a.txt", L"new\\con"),
        Json::Object{{"path", area.text(L"a.txt")}, {"folder", area.text(L"to")}, {"action", "copy"}}}}});
    const auto& items = plan["items"].asArray();
    MT_EQ(items[0]["to"].asString(), area.text(L"to\\a (2).txt"));
    MT_EQ(items[1]["to"].asString(), area.text(L"to\\a (3).txt"));
    MT_EQ(items[2]["problem"].asString(), "same");
    MT_EQ(items[3]["problem"].asString(), "name");
    MT_EQ(items[4]["problem"].asString(), "exists");
    const auto move = [&](std::wstring_view from, std::wstring_view to) { return Json::Object{{"path", area.text(from)}, {"to", area.text(to)}, {"action", "move"}}; };
    const auto result = run("file.sort.apply", Json::Object{{"items", Json::Array{move(L"a.txt", L"2024\\05\\a.txt"), move(L"in\\a.txt", L"to\\a.txt")}}});
    MT_EQ(result["moved"].asInt(), 1);
    MT_EQ(result["failed"].asArray()[0]["key"].asString(), "files.error.exists");
    MT_EQ(area.read(L"to\\a.txt"), "0");
    MT_CHECK(undo("file.sort")["failed"].asArray().empty());
    MT_EQ(area.names(), (Names{L"a.txt", L"in", L"to"}));
}

MT_TEST(rules_move_copy_and_recycle) {
    Area area;
    area.write(L"m", "m"), area.write(L"c", "c"), area.write(L"r", "r"), area.write(L"changed", "x");
    const auto known = [&](std::wstring_view name, const char* action) {
        const auto entry = *describe(area.path(name));
        return Json::Object{{"path", area.text(name)}, {"to", area.text(L"out\\" + std::wstring(name))}, {"action", action}, {"size", entry.size}, {"modified", milliseconds(entry.modified)}};
    };
    const Json input = Json::Object{{"items", Json::Array{known(L"m", "move"), known(L"c", "copy"), known(L"r", "recycle"), known(L"changed", "recycle")}}};
    area.write(L"changed", "grown");
    const auto result = run("file.rules.apply", input);
    MT_EQ(result["moved"].asInt() * 100 + result["copied"].asInt() * 10 + result["recycled"].asInt(), 111);
    MT_EQ(result["failed"].asArray()[0]["key"].asString(), "files.error.changed");
    MT_EQ(area.names(L"out"), (Names{L"c", L"m"}));
    MT_EQ(undo("file.rules")["done"].asInt(), 2);
    MT_EQ(area.names(), (Names{L"c", L"changed", L"m"}));
}

MT_TEST(listing_keeps_the_order_of_a_tree) {
    const Area area;
    area.write(L"b10"), area.write(L"b2"), area.write(L"z\\in\\deep", "12345"), area.write(L"z\\a", "1");
    const auto result = run("file.listing.scan", Json::Object{{"folder", area.text()}, {"depth", 2}});
    std::string names;
    for (const auto& item : result["items"].asArray()) names += item["name"].asString() + ";";
    MT_EQ(names, "z;z\\in;z\\a;b2;b10;");
    MT_EQ(result["items"].asArray()[0]["size"].asInt(), 6);
    MT_EQ(result["size"].asInt(), 8);
    run("file.listing.save", Json::Object{{"path", area.text(L"list.csv")}, {"text", "a"}, {"mark", true}});
    MT_EQ(area.read(L"list.csv"), "\xEF\xBB\xBF" "a");
}

MT_TEST(lockers_name_the_program_and_protect_the_system) {
    const Area area;
    const auto path = area.write(L"held");
    const auto file = openForReading(path);
    const auto items = run("file.lockers.find", Json::Object{{"paths", Json::Array{area.text()}}})["items"].asArray();
    MT_EQ(items.size(), 1u);
    MT_EQ(items[0]["id"].asInt(), static_cast<std::int64_t>(GetCurrentProcessId()));
    MT_EQ(items[0]["protection"].asString(), "own");
    MT_EQ(items[0]["files"].asArray()[0].asString(), narrow(path));
}

MT_TEST(cleaning_leaves_recent_and_used_files) {
    Area area;
    const auto before = tempHooks();
    int emptied = 0;
    tempHooks() = {[&] { return std::vector<TempPlace>{{"user", {area.path(L"temp")}, {}}, {"thumbnails", {area.path(L"thumbs")}, {L"thumbcache_"}}}; },
        [] { return std::pair<std::uint64_t, std::uint64_t>{70, 1}; }, [&] { return ++emptied > 0; }};
    area.write(L"temp\\old", "12"), area.write(L"temp\\new", "1"), area.write(L"temp\\used", "1"), area.write(L"temp\\whole\\x\\1", "123"), area.write(L"temp\\part\\old", "1"), area.write(L"temp\\part\\new", "1");
    area.write(L"thumbs\\thumbcache_1.db", "1"), area.write(L"thumbs\\settings", "1");
    for (const auto name : {L"temp\\old", L"temp\\used", L"temp\\whole\\x\\1", L"temp\\whole\\x", L"temp\\whole", L"temp\\part\\old", L"temp\\part", L"thumbs\\thumbcache_1.db", L"thumbs\\settings"}) age(area.path(name), 48);
    const auto held = openForReading(area.path(L"temp\\used"));
    const auto items = run("file.clean_temp.scan")["items"].asArray();
    MT_EQ(items[0]["size"].asInt(), 7);
    MT_EQ(items[0]["recent"].asInt(), 2);
    MT_EQ(items[1]["files"].asInt(), 1);
    MT_EQ(items[2]["size"].asInt(), 70);
    auto result = run("file.clean_temp.clean", Json::Object{{"ids", Json::Array{"user"}}, {"permanent", false}});
    MT_EQ(emptied, 0);
    MT_EQ(result["files"].asInt(), 3);
    MT_CHECK(std::ranges::find(area.recycled, area.path(L"temp\\whole")) != area.recycled.end());
    MT_EQ(area.names(L"temp"), (Names{L"new", L"part", L"used"}));
    MT_EQ(area.names(L"temp\\part"), (Names{L"new"}));
    MT_EQ(area.names(L"thumbs").size(), 2u);
    const auto count = area.recycled.size();
    result = run("file.clean_temp.clean", Json::Object{{"ids", Json::Array{"thumbnails", "bin"}}, {"permanent", true}});
    MT_EQ(emptied, 1);
    MT_EQ(area.recycled.size(), count);
    MT_EQ(area.names(L"thumbs"), (Names{L"settings"}));
    tempHooks() = before;
    MT_CHECK(!plausibleTemp(L"C:\\"));
    MT_CHECK(!plausibleTemp(L"C:\\Users"));
}
