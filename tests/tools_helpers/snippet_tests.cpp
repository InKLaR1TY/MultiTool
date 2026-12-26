#include "support.h"

using namespace mt;
using mt::test::call;
using mt::test::clean;
using mt::test::refusal;

namespace {

Json make(std::string_view name, std::string_view group, std::string_view text) {
    return Json::Object{{"name", name}, {"group", group}, {"text", text}};
}

std::string place(std::wstring_view name) { return helpers::narrow((dataDir() / name).native()); }

}

MT_TEST(snippets_are_saved_changed_and_removed) {
    clean();
    auto answer = call("text.snippet_add.save", make("  Подпись ", "Почта", "С уважением,\n{field:Имя}"));
    MT_EQ(answer["snippets"].asArray().size(), 1u);
    MT_CHECK(!answer["insert"].asBool());
    auto item = answer["snippets"].asArray()[0];
    MT_EQ(item["name"].asString(), "Подпись");
    item["text"] = "Другое";
    call("text.snippets.save", item);
    const auto now = call("text.snippets.list")["snippets"];
    MT_EQ(now.asArray().size(), 1u);
    MT_EQ(now.asArray()[0]["text"].asString(), "Другое");
    MT_EQ(now.asArray()[0]["id"], item["id"]);
    MT_EQ(refusal("text.snippets.save", item), "conflict");
    MT_EQ(refusal("text.snippets.remove", item), "conflict");
    MT_EQ(refusal("text.snippets.remove", Json::Object{{"id", item["id"]}}), "conflict");
    MT_EQ(call("text.snippets.list")["snippets"], now);
    MT_EQ(call("text.snippets.remove", now.asArray()[0])["snippets"].asArray().size(), 0u);
    MT_EQ(refusal("text.snippets.save", item), "gone");
    MT_EQ(refusal("text.snippets.save", make(" ", "", "x")), "tools.error.input");
    MT_EQ(refusal("text.snippets.save", make("x", "", "")), "tools.error.input");
}

MT_TEST(snippets_go_to_a_file_and_back_without_copies) {
    clean();
    call("text.snippets.save", make("Адрес", "", "Москва"));
    call("text.snippets.save", make("Код", "Работа", "a\tb\r\n\"c\""));
    call("text.snippets.export", Json::Object{{"path", place(L"out.json")}});
    const Json from = Json::Object{{"path", place(L"out.json")}};
    auto answer = call("text.snippets.import", from);
    MT_EQ(answer["added"].asInt(), 0);
    MT_EQ(answer["same"].asInt(), 2);
    const auto file = *readFile(dataDir() / L"out.json");
    clean();
    MT_CHECK(writeFileAtomic(dataDir() / L"out.json", "\xEF\xBB\xBF" + file));
    answer = call("text.snippets.import", from);
    MT_EQ(answer["added"].asInt(), 2);
    MT_EQ(answer["snippets"].asArray()[1]["text"].asString(), "a\tb\r\n\"c\"");
    MT_CHECK(writeFileAtomic(dataDir() / L"out.json", R"([{"name":"Новое","text":"1"},{"name":5,"text":"1"},"x"])"));
    answer = call("text.snippets.import", from);
    MT_EQ(answer["added"].asInt(), 1);
    MT_EQ(answer["wrong"].asInt(), 2);
    for (const auto* bad : {"", "{", "{}", "5"}) {
        MT_CHECK(writeFileAtomic(dataDir() / L"out.json", bad));
        MT_EQ(refusal("text.snippets.import", from), "format");
    }
    MT_EQ(call("text.snippets.list")["snippets"].asArray().size(), 3u);
}

MT_TEST(nothing_is_inserted_without_a_window) {
    MT_EQ(refusal("text.snippets.insert", Json::Object{{"text", "x"}, {"left", 0}}), "window");
    MT_EQ(refusal("text.snippets.insert", Json::Object{{"text", "x"}, {"left", 5000}}), "tools.error.input");
}
