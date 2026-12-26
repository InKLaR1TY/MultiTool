#include "support.h"

using namespace mt;
using mt::test::call;
using mt::test::clean;
using mt::test::refusal;

namespace {

Json save(std::string_view text, const Json& id = "", const Json& base = "") {
    return call("help.notes.save", Json::Object{{"id", id}, {"text", text}, {"base", base}});
}

std::size_t count(std::string_view query, bool trash = false) {
    return call("help.notes.list", Json::Object{{"query", query}, {"trash", trash}})["notes"].asArray().size();
}

}

MT_TEST(notes_are_kept_found_and_ordered) {
    clean();
    MT_EQ(count(""), 0u);
    const auto first = save("\n  Список покупок  \nМолоко и ХЛЕБ\nсыр");
    Sleep(30);
    const auto second = save("План");
    auto list = call("help.notes.list")["notes"];
    MT_EQ(list.asArray()[0]["title"].asString(), "План");
    MT_EQ(list.asArray()[1]["title"].asString(), "Список покупок");
    MT_EQ(list.asArray()[1]["preview"].asString(), "Молоко и ХЛЕБ");
    MT_EQ(count("молоко"), 1u);
    MT_EQ(count("хлеб\nсыр"), 1u);
    MT_EQ(count("нет такого"), 0u);
    Sleep(30);
    save("Список", first["id"], first["stamp"]);
    MT_EQ(call("help.notes.list")["notes"].asArray()[0]["title"].asString(), "Список");
}

MT_TEST(two_windows_do_not_overwrite_a_note) {
    clean();
    const auto note = save("one");
    const auto mine = save("two", note["id"], note["stamp"]);
    MT_EQ(refusal("help.notes.save", Json::Object{{"id", note["id"]}, {"text", "three"}, {"base", note["stamp"]}}), "conflict");
    MT_EQ(call("help.notes.read", Json::Object{{"id", note["id"]}})["text"].asString(), "two");
    call("help.notes.delete", Json::Object{{"id", note["id"]}});
    MT_EQ(refusal("help.notes.save", Json::Object{{"id", note["id"]}, {"text", "four"}, {"base", mine["stamp"]}}), "gone");
    MT_EQ(count("", true), 1u);
    MT_EQ(call("help.notes.list")["trash"].asInt(), 1);
    call("help.notes.restore", Json::Object{{"id", note["id"]}});
    MT_EQ(count(""), 1u);
    MT_EQ(call("help.notes.read", Json::Object{{"id", note["id"]}})["stamp"], mine["stamp"]);
}

MT_TEST(a_note_name_cannot_leave_the_folder) {
    clean();
    MT_CHECK(writeFileAtomic(dataDir() / L"settings.txt", "secret"));
    for (const auto* id : {"../settings", "..\\settings", "trash/x", "a.b", "C:x"}) {
        MT_EQ(refusal("help.notes.read", Json::Object{{"id", id}}), "tools.error.input");
        MT_EQ(refusal("help.notes.delete", Json::Object{{"id", id}}), "tools.error.input");
    }
}

MT_TEST(notes_are_exported) {
    clean();
    const auto note = save("Счёт: 5/7?\nстрока");
    save("Счёт: 5/7?");
    const auto target = dataDir() / L"out";
    std::filesystem::create_directories(target);
    const auto folder = helpers::narrow(target.native());
    MT_EQ(call("help.notes.export_all", Json::Object{{"path", folder}})["count"].asInt(), 2);
    int files = 0;
    for (const auto& entry : std::filesystem::directory_iterator(target)) files += entry.path().native().find(L"Счёт  5 7") != std::wstring::npos;
    MT_EQ(files, 2);
    call("help.notes.export", Json::Object{{"id", note["id"]}, {"path", folder + "\\one.txt"}});
    MT_EQ(*readFile(target / L"one.txt"), "Счёт: 5/7?\r\nстрока");
}

MT_TEST(an_unsaved_text_has_its_own_file) {
    clean();
    std::string text;
    while (text.size() < 3 * 1024 * 1024) text += "Черновик ";
    const auto draft = [](std::string_view key, std::string_view body) { return Json(Json::Object{{"key", key}, {"id", ""}, {"base", ""}, {"text", body}}); };
    call("help.notes.draft_save", draft("a1", "x"));
    call("help.notes.draft_save", draft("a1", text));
    Sleep(30);
    call("help.notes.draft_save", draft("b2", "second"));
    const auto drafts = call("help.notes.draft_list")["drafts"];
    MT_EQ(drafts.asArray().size(), 2u);
    MT_CHECK(drafts.asArray()[0]["text"].asString() == text);
    MT_EQ(drafts.asArray()[1]["key"].asString(), "b2");
    MT_EQ(count(""), 0u);
    call("help.notes.draft_drop", Json::Object{{"key", "a1"}});
    call("help.notes.draft_drop", Json::Object{{"key", "a1"}});
    MT_EQ(call("help.notes.draft_list")["drafts"].asArray().size(), 1u);
    MT_EQ(refusal("help.notes.draft_save", draft("../b", "x")), "tools.error.input");
    MT_EQ(refusal("help.notes.draft_drop", Json::Object{{"key", "..\\b"}}), "tools.error.input");
}
