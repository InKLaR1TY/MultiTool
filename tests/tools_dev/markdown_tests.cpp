#include "shared/strings.h"
#include "test.h"
#include "web/module.h"

#include <windows.h>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <thread>

namespace mt::dev { web::Module module(); }

using namespace mt;

namespace {

struct Folder {
    std::filesystem::path path = std::filesystem::temp_directory_path() / (L"mt-markdown-" + std::to_wstring(GetCurrentProcessId()));
    Folder() { std::filesystem::create_directories(path); }
    ~Folder() { std::error_code error; std::filesystem::remove_all(path, error); }
};

std::string name(const std::filesystem::path& path) { return wideToUtf8(path.native()).value(); }
void put(const std::filesystem::path& path, const std::string& text) { std::ofstream(path, std::ios::binary) << text; }
std::string get(const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(file), {}};
}

Json run(const char* operation, const Json& input) {
    web::Call call;
    return dev::module().operations.at(operation)(input, call);
}

std::string failure(const char* operation, const Json& input) {
    try { run(operation, input); } catch (const web::ToolError& error) { return error.key; }
    return {};
}

Json saving(const std::filesystem::path& path, std::string text, const Json& how) {
    return Json::Object{{"path", name(path)}, {"text", std::move(text)}, {"encoding", how["encoding"]}, {"bom", how["bom"]}, {"crlf", how["crlf"]}, {"stamp", how["stamp"]}};
}

}

MT_TEST(markdown_keeps_line_ends_and_encoding) {
    const Folder folder;
    const auto path = folder.path / L"заметка.md";
    put(path, "\xEF\xBB\xBF# Имя\r\nтекст\r\n");
    const auto opened = run("dev.markdown.open", Json::Object{{"path", name(path)}});
    MT_EQ(opened["text"].asString(), "# Имя\r\nтекст\r\n");
    MT_CHECK(opened["bom"].asBool() && opened["crlf"].asBool());
    const auto saved = run("dev.markdown.save", saving(path, "# Имя\nновый\n", opened));
    MT_EQ(get(path), "\xEF\xBB\xBF# Имя\r\nновый\r\n");
    MT_EQ(saved["encoding"].asString(), "utf-8");
    MT_EQ(run("dev.markdown.open", Json::Object{{"path", name(path)}})["stamp"].asString(), saved["stamp"].asString());

    const std::string old = "\xCF\xF0\xE8\xE2\xE5\xF2, \xFD\xF2\xEE \xF1\xF2\xE0\xF0\xFB\xE9 \xF2\xE5\xEA\xF1\xF2 \xE1\xE5\xE7 \xFE\xED\xE8\xEA\xEE\xE4\xE0\n";
    put(path, old);
    const auto ansi = run("dev.markdown.open", Json::Object{{"path", name(path)}});
    MT_EQ(ansi["encoding"].asString(), "windows-1251");
    run("dev.markdown.save", saving(path, ansi["text"].asString(), ansi));
    MT_EQ(get(path), old);
    MT_EQ(run("dev.markdown.save", saving(path, "日本", run("dev.markdown.open", Json::Object{{"path", name(path)}})))["encoding"].asString(), "utf-8");
    MT_EQ(get(path), "日本");
}

MT_TEST(markdown_tells_what_it_cannot_keep) {
    const Folder folder;
    const auto path = folder.path / L"a.md";
    const auto look = [&](const std::string& bytes) { put(path, bytes); return run("dev.markdown.open", Json::Object{{"path", name(path)}}); };
    std::string good;
    for (int i = 0; i < 3; ++i) good += "Привет, мир. Это обычный текст.\n";
    MT_CHECK(!look(good)["damaged"].asBool() && !look(good)["mixed"].asBool());
    const auto broken = look(good + "caf\xE9 end\n");
    MT_CHECK(broken["encoding"].asString() == "utf-8" && broken["damaged"].asBool());
    std::string late = "xxxxxxxxxx";
    for (int i = 0; i < 30; ++i) late += "\xC3\xA9";
    MT_CHECK(look(late + std::string(300000, ' ') + "\xCF\xF0\xE8\xE2\xE5\xF2")["damaged"].asBool());
    MT_CHECK(!look(late + std::string(300000, ' ') + "Привет")["damaged"].asBool());
    const auto mixed = look("a\r\nb\nc\r\n");
    MT_CHECK(mixed["mixed"].asBool() && mixed["crlf"].asBool());
    MT_CHECK(look("a\nb\r\nc\n")["mixed"].asBool() && !look("a\nb\r\nc\n")["crlf"].asBool());
    MT_CHECK(look("a\rb\r")["mixed"].asBool());
}

MT_TEST(markdown_drafts_live_side_by_side) {
    const Folder folder;
    std::wstring before(GetEnvironmentVariableW(L"MULTITOOL_DATA_DIR", nullptr, 0), L'\0');
    before.resize(GetEnvironmentVariableW(L"MULTITOOL_DATA_DIR", before.data(), static_cast<DWORD>(before.size())));
    struct Back { const std::wstring& value; ~Back() { SetEnvironmentVariableW(L"MULTITOOL_DATA_DIR", value.empty() ? nullptr : value.c_str()); } } const back{before};
    MT_CHECK(SetEnvironmentVariableW(L"MULTITOOL_DATA_DIR", folder.path.c_str()));
    const std::string first(32, 'a'), second(32, 'b');
    const auto keep = [](const std::string& id, const std::string& text, const char* path) { return Json::Object{{"id", id}, {"text", text}, {"file", Json::Object{{"path", path}, {"encoding", "utf-8"}}}}; };
    const auto listed = [] { return run("dev.markdown.drafts", Json::Object{})["items"].asArray(); };
    run("dev.markdown.keep", keep(first, "# Первый\r\nтекст\n\n", "C:\\a.md"));
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
    const std::string large(15 * 1024 * 1024, 'x');
    run("dev.markdown.keep", keep(second, large, ""));
    MT_CHECK(run("dev.markdown.draft", Json::Object{{"id", second}})["text"].asString() == large);
    auto items = listed();
    MT_EQ(items.size(), 2u);
    MT_CHECK(std::filesystem::exists(folder.path / L"drafts"));
    MT_CHECK(items[0]["id"].asString() == second && items[1]["path"].asString() == "C:\\a.md");
    MT_EQ(items[1]["title"].asString(), "Первый");
    const auto read = run("dev.markdown.draft", Json::Object{{"id", first}});
    MT_EQ(read["text"].asString(), "# Первый\r\nтекст\n\n");
    MT_EQ(read["file"]["encoding"].asString(), "utf-8");
    run("dev.markdown.leave", Json::Object{{"id", first}});
    const HANDLE other = CreateMutexW(nullptr, FALSE, (L"Local\\MultiTool.Draft." + std::wstring(32, L'a')).c_str());
    MT_EQ(listed().size(), 1u);
    MT_EQ(failure("dev.markdown.draft", Json::Object{{"id", first}}), "draft.busy");
    MT_EQ(failure("dev.markdown.keep", keep(first, "mine", "")), "draft.busy");
    MT_EQ(failure("dev.markdown.forget", Json::Object{{"id", first}}), "draft.busy");
    CloseHandle(other);
    MT_EQ(run("dev.markdown.draft", Json::Object{{"id", first}})["text"].asString(), read["text"].asString());
    for (const auto& id : {first, second}) run("dev.markdown.forget", Json::Object{{"id", id}});
    MT_CHECK(listed().empty());
    MT_EQ(failure("dev.markdown.draft", Json::Object{{"id", first}}), "draft.gone");
    MT_EQ(failure("dev.markdown.keep", keep("../../x", "", "")), "tools.error.input");
    MT_EQ(failure("dev.markdown.keep", keep(first, large + 'x', "")), "draft.large");
}

MT_TEST(markdown_notices_changes_and_refuses_bad_files) {
    const Folder folder;
    const auto path = folder.path / L"a.md";
    put(path, "one");
    const auto opened = run("dev.markdown.open", Json::Object{{"path", name(path)}});
    put(path, "other text");
    MT_EQ(failure("dev.markdown.save", saving(path, "two", opened)), "dev.markdown.changed");
    MT_EQ(get(path), "other text");
    put(folder.path / L"b.md", std::string("a\0b\0\1", 5));
    MT_EQ(failure("dev.markdown.open", Json::Object{{"path", name(folder.path / L"b.md")}}), "error.binary");
    put(folder.path / L"c.md", std::string(5 * 1024 * 1024 + 1, 'a'));
    MT_EQ(failure("dev.markdown.open", Json::Object{{"path", name(folder.path / L"c.md")}}), "error.large");
    MT_EQ(failure("dev.markdown.open", Json::Object{{"path", name(folder.path)}}), "tools.error.path");
    MT_EQ(failure("dev.markdown.open", Json::Object{{"path", "a.md"}}), "tools.error.path");
    MT_EQ(failure("dev.markdown.save", Json::Object{{"path", name(folder.path)}, {"text", "x"}}), "tools.error.path");
    put(folder.path / L"empty.md", "");
    MT_EQ(run("dev.markdown.open", Json::Object{{"path", name(folder.path / L"empty.md")}})["text"].asString(), "");
}
