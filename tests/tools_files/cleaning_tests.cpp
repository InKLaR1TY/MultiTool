#include "area.h"

#include <algorithm>

namespace {

std::string big(char first, char middle, char last) {
    std::string text(400000, 'x');
    text.front() = first, text[200000] = middle, text.back() = last;
    return text;
}

Json folders(const Area& area) { return Json::Object{{"folders", Json::Array{area.text()}}}; }

std::vector<std::vector<std::wstring>> groupsOf(const Json& result) {
    std::vector<std::vector<std::wstring>> groups;
    for (const auto& group : result["groups"].asArray()) {
        std::vector<std::wstring> names;
        for (const auto& file : group["files"].asArray()) names.push_back(nameOf(wide(file["path"].asString())));
        std::ranges::sort(names);
        groups.push_back(names);
    }
    std::ranges::sort(groups);
    return groups;
}

Json known(const Json& group, std::initializer_list<std::wstring_view> names) {
    Json::Array list;
    for (const auto name : names) for (const auto& file : group["files"].asArray())
        if (nameOf(wide(file["path"].asString())) == name) list.push_back(Json::Object{{"path", file["path"]}, {"size", group["size"]}, {"modified", file["modified"]}});
    return list;
}

using Groups = std::vector<std::vector<std::wstring>>;

}

MT_TEST(duplicates_compare_the_whole_content) {
    const Area area;
    area.write(L"a1", big('a', 'a', 'a')), area.write(L"in\\a2", big('a', 'a', 'a')), area.write(L"middle", big('a', 'b', 'a')), area.write(L"end", big('a', 'a', 'b'));
    area.write(L"s1", "small"), area.write(L"s2", "small"), area.write(L"s3", "smalL");
    MT_EQ(groupsOf(run("file.duplicates.find", folders(area))), (Groups{{L"a1", L"a2"}, {L"s1", L"s2"}}));
}

MT_TEST(duplicates_do_not_count_hard_links_empty_and_cloud_files) {
    const Area area;
    area.write(L"a", "same"), area.write(L"b", "same"), area.write(L"cloud", "same"), area.write(L"e1", ""), area.write(L"e2", "");
    MT_CHECK(CreateHardLinkW(area.path(L"link").c_str(), area.path(L"a").c_str(), nullptr));
    MT_CHECK(SetFileAttributesW(area.path(L"cloud").c_str(), FILE_ATTRIBUTE_OFFLINE));
    auto result = run("file.duplicates.find", folders(area));
    const auto groups = groupsOf(result);
    MT_EQ(groups.size(), 1u);
    MT_EQ(groups[0].size(), 2u);
    MT_EQ(result["links"].asInt(), 1);
    MT_EQ(result["skipped"]["items"].asArray().at(0)["reason"].asString(), "cloud");
    auto input = folders(area);
    input.asObject().emplace_back("empty", true);
    result = run("file.duplicates.find", input);
    MT_CHECK(std::ranges::count(groupsOf(result), std::vector<std::wstring>{L"e1", L"e2"}) == 1);
}

MT_TEST(duplicates_never_open_cloud_files) {
    Entry entry;
    entry.attributes = FILE_ATTRIBUTE_RECALL_ON_DATA_ACCESS;
    MT_CHECK(entry.cloud());
    entry.attributes = FILE_ATTRIBUTE_REPARSE_POINT;
    entry.tag = IO_REPARSE_TAG_CLOUD_6;
    MT_CHECK(!entry.link());
    entry.tag = IO_REPARSE_TAG_MOUNT_POINT;
    MT_CHECK(entry.link());
    entry.tag = IO_REPARSE_TAG_SYMLINK;
    MT_CHECK(entry.link());
}

MT_TEST(duplicates_always_keep_one_copy) {
    const Area area;
    area.write(L"a", "same"), area.write(L"b", "same"), area.write(L"c", "same");
    const auto group = run("file.duplicates.find", folders(area))["groups"].asArray().at(0);
    const auto recycle = [&](Json keep, Json remove) {
        return run("file.duplicates.recycle", Json::Object{{"groups", Json::Array{Json::Object{{"keep", std::move(keep)}, {"remove", std::move(remove)}}}}});
    };
    MT_EQ(recycle(Json::Array{}, known(group, {L"a", L"b", L"c"}))["failed"].asArray().size(), 3u);
    MT_EQ(recycle(known(group, {L"a"}), known(group, {L"a"}))["failed"].asArray().size(), 1u);
    MT_CHECK(area.recycled.empty());
    area.write(L"a", "changed");
    MT_EQ(recycle(known(group, {L"a"}), known(group, {L"b"}))["failed"].asArray().size(), 1u);
    MT_CHECK(area.recycled.empty());
    const auto result = recycle(known(group, {L"a", L"c"}), known(group, {L"b"}));
    MT_EQ(result["removed"].asArray().size(), 1u);
    MT_EQ(area.names(), (std::vector<std::wstring>{L"a", L"c"}));
}

MT_TEST(large_files_are_found_in_order) {
    const Area area;
    area.write(L"1", std::string(100, 'x')), area.write(L"in\\3", std::string(300, 'x')), area.write(L"2", std::string(200, 'x')), area.write(L"0", "");
    auto input = folders(area);
    input.asObject().emplace_back("count", 2);
    const auto result = run("file.large.find", input);
    const auto& items = result["items"].asArray();
    MT_EQ(items.size(), 2u);
    MT_EQ(items[0]["size"].asInt(), 300);
    MT_EQ(items[1]["size"].asInt(), 200);
    MT_EQ(result["bytes"].asInt(), 600);
    area.write(L"2", "grown");
    const auto removed = run("file.large.recycle", Json::Object{{"items", result["items"]}});
    MT_EQ(removed["removed"].asArray().size(), 1u);
    MT_EQ(removed["failed"].asArray().at(0)["key"].asString(), "files.error.changed");
}

MT_TEST(empty_folders_are_found_at_the_top) {
    const Area area;
    area.folder(L"a\\b\\c"), area.folder(L"d\\e"), area.write(L"d\\file"), area.write(L"f\\desktop.ini", "i");
    auto result = run("file.empty_folders.find", folders(area));
    std::vector<std::wstring> names;
    for (const auto& item : result["items"].asArray()) names.push_back(nameOf(wide(item["path"].asString())));
    std::ranges::sort(names);
    MT_EQ(names, (std::vector<std::wstring>{L"a", L"e"}));
    auto input = folders(area);
    input.asObject().emplace_back("leftovers", true);
    MT_EQ(run("file.empty_folders.find", input)["items"].asArray().size(), 3u);
    area.write(L"a\\b\\new");
    const auto removed = run("file.empty_folders.recycle", Json::Object{{"folders", Json::Array{area.text()}}, {"items", Json::Array{area.text(L"a"), area.text(L"d\\e")}}});
    MT_EQ(removed["removed"].asArray().size(), 1u);
    MT_EQ(removed["failed"].asArray().at(0)["key"].asString(), "file.empty_folders.error.filled");
    MT_CHECK(exists(area.path(L"a\\b\\new")));
}

MT_TEST(disk_adds_up_folders) {
    const Area area;
    area.write(L"a\\b\\1", std::string(10, 'x')), area.write(L"a\\2", std::string(20, 'x')), area.write(L"3", std::string(5, 'x'));
    const auto top = run("file.disk.scan", Json::Object{{"folder", area.text()}});
    MT_EQ(top["size"].asInt(), 35);
    MT_EQ(top["files"].asInt(), 3);
    MT_EQ(top["folders"].asInt(), 2);
    const auto& first = top["items"].asArray().at(0);
    MT_EQ(first["size"].asInt(), 30);
    const auto inner = run("file.disk.open", Json::Object{{"id", first["id"]}});
    MT_EQ(inner["items"].asArray().size(), 2u);
    MT_EQ(inner["trail"].asArray().size(), 2u);
    MT_EQ(refusal("file.disk.scan", Json::Object{{"folder", "C:\\Windows"}}), "files.error.system");
}

MT_TEST(searches_do_not_follow_links) {
    const Area area;
    area.write(L"real\\file", "12345");
    makeJunction(area.path(L"way"), area.path(L"real"));
    const auto result = run("file.disk.scan", Json::Object{{"folder", area.text()}});
    MT_EQ(result["size"].asInt(), 5);
    MT_EQ(result["skipped"]["items"].asArray().at(0)["reason"].asString(), "link");
    MT_EQ(run("file.empty_folders.find", folders(area))["items"].asArray().size(), 0u);
}

MT_TEST(searches_can_be_stopped) {
    const Area area;
    std::stop_source source;
    source.request_stop();
    std::string key;
    try { run("file.large.find", folders(area), source.get_token()); } catch (const web::ToolError& error) { key = error.key; }
    MT_EQ(key, "tools.error.cancelled");
}
